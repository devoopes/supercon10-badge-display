// Caltrans highway conditions (roads.dot.ca.gov), for any California highway.
// Options: highway ("SR 1"), and optionally landmarks (places in road order) and watch (the
// first and last landmark of the stretch that matters).
#include "source.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MAX_REPORTS 40
#define MAX_LANDMARKS 32

// Worst last.
typedef enum { CLEAR, RAMP, RESTRICTED, SNOW, CHAINS, CLOSED } verdict_t;
static const struct { status_level_t level; const char *headline; } verdicts[] = {
    [CLEAR] = {STATUS_CLEAR, "NO RESTRICTIONS REPORTED"},
    [RAMP] = {STATUS_MINOR, "ONLY RAMP CLOSURES REPORTED"},
    [RESTRICTED] = {STATUS_ALERT, "RESTRICTIONS REPORTED"},
    [SNOW] = {STATUS_SEVERE, "SNOW OR ICE CONDITIONS"},
    [CHAINS] = {STATUS_SEVERE, "CHAIN CONTROLS IN EFFECT"},
    [CLOSED] = {STATUS_SEVERE, "CLOSED"},
};

// Turns HTML into plain text in place, without tags or <strong> area headings such as
// "[IN THE CENTRAL CALIFORNIA AREA]".
static void plain(char *s)
{
    static const struct { const char *entity; char c; } entities[] = {
        {"&amp;", '&'}, {"&nbsp;", ' '}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&#39;", '\''}};
    char *in = s, *out = s;
    while (*in) {
        if (*in == '<') {
            char *end = !strncasecmp(in, "<strong", 7) ? strcasestr(in, "</strong") : in;
            end = end ? strchr(end, '>') : NULL;
            if (!end) break;
            in = end + 1;
            *out++ = ' ';
            continue;
        }
        size_t length = 1;
        char c = *in;
        for (unsigned i = 0; i < sizeof(entities) / sizeof(entities[0]); i++)
            if (!strncmp(in, entities[i].entity, strlen(entities[i].entity))) {
                length = strlen(entities[i].entity);
                c = entities[i].c;
            }
        *out++ = c;
        in += length;
    }
    *out = 0;
    tidy(s, strlen(s) + 1, s);
}

// Finds the text after <h3>highway</h3>, ending it before the next section or the page footer.
static char *find_section(char *page, const char *highway)
{
    for (char *h = strcasestr(page, "<h3"); h; h = strcasestr(h + 3, "<h3")) {
        char *text = strchr(h, '>'), *end = text ? strchr(text, '<') : NULL;
        if (!end) return NULL;
        char name[24];
        *end = 0;
        tidy(name, sizeof(name), text + 1);
        *end = '<';
        if (strcasecmp(name, highway)) continue;
        static const char *const stops[] = {"<h3", "<hr", "Back to Top"};
        for (int i = 0; i < 3; i++) {
            char *stop = strcasestr(end, stops[i]);
            if (stop) *stop = 0;
        }
        return end;
    }
    return NULL;
}

// Next <p>, but not other tags that start with p. Returns the text after it.
static char *next_paragraph(char *at)
{
    while ((at = strcasestr(at, "<p"))) {
        if (at[2] == '>' || isspace((unsigned char)at[2])) return strchr(at, '>');
        at += 2;
    }
    return NULL;
}

static void uppercase(char *s)
{
    for (; *s; s++) *s = (char)toupper((unsigned char)*s);
}

static verdict_t judge(char *upper)
{
    bool ramp = false;
    // "The off-ramp to Main St is closed" isn't the road; "Is closed from the off-ramp" is. Each
    // "closed" is judged by the words before it, so a closed ramp can't hide a closed road.
    char *before = upper;
    for (char *closed; (closed = strstr(before, "CLOSED")); before = closed + strlen("CLOSED")) {
        *closed = 0;
        ramp = has_word(before, "RAMP") || has_word(before, "RAMPS") || has_word(before, "CONNECTOR") ||
               has_word(before, "CONNECTORS");
        *closed = 'C';
        if (!ramp) return CLOSED;
    }
    if (strstr(upper, "CHAIN")) return CHAINS;
    if (strstr(upper, "SNOW") || has_word(upper, "ICE") || has_word(upper, "ICY")) return SNOW;
    if (ramp) return RAMP;
    return strstr(upper, "NO TRAFFIC RESTRICTIONS") ? CLEAR : RESTRICTED;
}

// Whether a report touches the watched stretch. If its place isn't recognized, it does.
static bool nearby(const char *upper, const char *landmarks, const char *watch)
{
    int first = -1, last = -1, from = -1, to = -1, index = 0;
    for (const char *p = landmarks; *p && index < MAX_LANDMARKS; index++) {
        size_t n = strcspn(p, ",");
        char name[48];
        tidy(name, n + 1 < sizeof(name) ? n + 1 : sizeof(name), p);
        size_t split = strcspn(watch, ",");
        if (strlen(name) == split && !strncmp(name, watch, split)) from = index;
        if (watch[split] && !strcmp(name, watch + split + 1)) to = index;
        uppercase(name);
        if (has_word(upper, name)) {
            if (first < 0) first = index;
            last = index;
        }
        p += n + (p[n] == ',');
    }
    if (from < 0 || to < 0 || first < 0) return true;
    // "5 mi east of Meyers" may be past the next landmark, so allow one more each way.
    int spare = has_word(upper, "MI") ? 1 : 0;
    return first - spare <= to && last + spare >= from;
}

static void parse(char *page, const option_t *options, time_t now, status_t *out)
{
    (void)now;
    static const char time_marker[] = "latest reported as of ";
    char as_of[sizeof(out->as_of)] = "";
    char *reported = strstr(page, time_marker);
    if (reported) {
        reported += sizeof(time_marker) - 1;
        char *end = reported + strcspn(reported, "<"), saved = *end;
        *end = 0;
        tidy(as_of, sizeof(as_of), reported);
        *end = saved;
        size_t length = strlen(as_of);
        if (length && as_of[length - 1] == '.') as_of[length - 1] = 0;
    }

    char *section = find_section(page, option(options, "highway"));
    if (!section) return;
    static struct { char *text; verdict_t verdict; bool here; } reports[MAX_REPORTS];
    int count = 0;
    verdict_t worst = CLEAR;
    bool elsewhere = false;
    for (char *p = next_paragraph(section); p;) {
        char *text = p + 1;
        p = next_paragraph(text);
        // End this paragraph where the next one's tag starts.
        if (p) for (char *tag = p; tag >= text; tag--) if (*tag == '<') { *tag = 0; break; }
        plain(text);
        if (!*text) continue;
        if (count == MAX_REPORTS) return;  // Far more than any real page: don't guess.
        // Judge the whole report in capitals, then put the original back for the screen.
        char *upper = strdup(text);
        if (!upper) return;
        uppercase(upper);
        verdict_t verdict = judge(upper);
        bool here = verdict == CLEAR || nearby(upper, option(options, "landmarks"), option(options, "watch"));
        free(upper);
        if (here && verdict > worst) worst = verdict;
        if (!here) elsewhere = true;
        reports[count].text = text;
        reports[count].verdict = verdict;
        reports[count++].here = here;
    }
    if (!count) return;

    strcpy(out->as_of, as_of);
    if (worst == CLEAR && elsewhere) {
        source_set(out, STATUS_MINOR, "NO RESTRICTIONS ON THIS STRETCH");
        for (int i = 0; i < count; i++)
            if (!reports[i].here) {
                source_add(out, "Elsewhere: ");
                size_t used = strlen(out->text);
                strncpy(out->text + used, reports[i].text, sizeof(out->text) - 1 - used);
            }
        return;
    }
    source_set(out, verdicts[worst].level, "%s", verdicts[worst].headline);
    if (worst == CLEAR) {
        source_add(out, reports[0].text);
        return;
    }
    for (int v = worst; v > CLEAR; v--)
        for (int i = 0; i < count; i++)
            if (reports[i].here && (int)reports[i].verdict == v) source_add(out, reports[i].text);
}

const source_t source_caltrans = {"Caltrans highway conditions", "Caltrans", "Caltrans highway information", parse, SOURCE_ROAD, false};
