// Commuter rail around Dallas-Fort Worth: DCTA's A-train and Trinity Metro's TEXRail.
// Both send rider alerts by email through GovDelivery, which also publishes them as RSS, newest first.
// Option: line ("A-train" or "TEXRail"). Keep the rules the same as in relay/sources/dfw_rail.py.
#include "source.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_ENTRIES 12
#define RECENT (6 * 3600)       // A delay older than this is over, even if nobody said so.
#define DAY (24 * 3600)         // Suspensions and systemwide notices stay up longer.
#define ABANDONED (45 * DAY)    // Nothing new for this long: the agency has probably moved its alerts elsewhere.

static const char *const resolved[] = {"back on schedule", "on time", "resumed", "restored", NULL};
static const char *const unresolved[] = {"delay", "will", "not ", NULL};
static const char *const suspended[] = {"suspended", "suspension", "no service", "bus bridge", NULL};
static const char *const disrupted[] = {"suspend", "cancel", "no service", "not operat", "not run", "will not", "not be ",
    "delay", "interrupt", "hourly", "modified", "reduced", "closed", "end service", "detour", NULL};

typedef struct { char key[200], text[320]; status_level_t level; } entry_t;

// Finds phrase in text, ignoring case.
static char *find(const char *text, const char *phrase)
{
    size_t length = strlen(phrase);
    for (; *text; text++)
        if (!strncasecmp(text, phrase, length)) return (char *)text;
    return NULL;
}

static bool any_of(const char *const *phrases, const char *text)
{
    for (; *phrases; phrases++)
        if (find(text, *phrases)) return true;
    return false;
}

// "Tue, 29 Dec 2026 19:30:20 -0600" -> Unix time, and "Dec 29, 7:30 PM" as the agency wrote it. 0 if it isn't a date.
static time_t read_date(const char *text, char *local, size_t size)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char name[4], sign;
    int day, year, hour, minute, second, zone;
    if (sscanf(text, " %*3s, %d %3s %d %d:%d:%d %c%4d", &day, name, &year, &hour, &minute, &second, &sign, &zone) != 8) return 0;
    const char *at = strstr(months, name);
    if (strlen(name) != 3 || !at || (at - months) % 3 || (sign != '-' && sign != '+') || hour > 23 || hour < 0) return 0;
    int month = (int)(at - months) / 3 + 1;
    snprintf(local, size, "%s %d, %d:%02d %s", name, day, hour % 12 ? hour % 12 : 12, minute, hour >= 12 ? "PM" : "AM");
    // Days since 1970, counting years from March so the leap day comes last.
    int y = year - (month <= 2), m = (month + 9) % 12;
    long long days = 365LL * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + day - 1 - 719468;
    int offset = (zone / 100 * 3600 + zone % 100 * 60) * (sign == '-' ? -1 : 1);
    return (time_t)(days * 86400 + hour * 3600 + minute * 60 + second - offset);
}

// Reads one "&...;" or one character that isn't plain ASCII. Returns how much to skip; *out is 0 to drop it.
static size_t special(const char *p, char *out)
{
    static const struct { const char *code; char plain; } known[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&nbsp;", ' '}, {"&ndash;", '-'},
        {"&mdash;", '-'}, {"&lsquo;", '\''}, {"&rsquo;", '\''}, {"&ldquo;", '"'}, {"&rdquo;", '"'},
        {"\xC2\xA0", ' '}, {"\xE2\x80\x93", '-'}, {"\xE2\x80\x94", '-'}, {"\xE2\x80\x98", '\''}, {"\xE2\x80\x99", '\''},
        {"\xE2\x80\x9C", '"'}, {"\xE2\x80\x9D", '"'}};
    for (unsigned i = 0; i < sizeof(known) / sizeof(known[0]); i++)
        if (!strncmp(p, known[i].code, strlen(known[i].code))) {
            *out = known[i].plain;
            return strlen(known[i].code);
        }
    *out = 0;
    if (*p != '&') return 1;
    size_t length = strspn(p + 1, "#abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") + 1;
    if (p[length] != ';' || length == 1) {  // Just an "&".
        *out = '&';
        return 1;
    }
    if (p[1] == '#') {
        long code = p[2] == 'x' || p[2] == 'X' ? strtol(p + 3, NULL, 16) : strtol(p + 2, NULL, 10);
        *out = code == 8211 || code == 8212 ? '-' : code == 8216 || code == 8217 ? '\'' : code == 8220 || code == 8221 ? '"'
             : code == 160 || code == 9 || code == 10 || code == 13 ? ' ' : code >= 32 && code < 127 ? (char)code : 0;
    }
    return length + 1;
}

// Turns an email's HTML into lines of plain ASCII, in place. The result is never longer.
static void plain(char *html)
{
    static const char *const inline_tags[] = {"a", "b", "strong", "em", "i", "u", "span", "font", NULL};
    char *out = html, gap = 0;  // gap: the space or line break waiting to be written
    for (const char *p = html; *p;) {
        char c = *p;
        if (!strncmp(p, "<![CDATA[", 9)) { p += 9; continue; }
        if (!strncmp(p, "]]>", 3)) { p += 3; continue; }
        const char *end = !strncmp(p, "<style", 6) ? strstr(p, "</style>") : !strncmp(p, "<!--", 4) ? strstr(p, "-->") : NULL;
        if (end) { p = end + (*p == '<' && p[1] == 's' ? 8 : 3); continue; }
        if (c == '<' && (end = strchr(p, '>'))) {
            const char *name = p + 1 + (p[1] == '/');
            size_t length = 0;
            while (isalnum((unsigned char)name[length])) length++;
            bool same_line = false;
            for (int i = 0; inline_tags[i]; i++)
                if (strlen(inline_tags[i]) == length && !strncasecmp(name, inline_tags[i], length)) same_line = true;
            if (!same_line) gap = '\n';
            else if (!gap) gap = ' ';
            p = end + 1;
            continue;
        }
        if (c == '&' || (unsigned char)c > 126) p += special(p, &c);
        else p++;
        if (!c) continue;
        if (isspace((unsigned char)c)) {
            if (!gap) gap = ' ';
            continue;
        }
        if (gap && out > html) *out++ = gap;
        gap = 0;
        *out++ = c;
    }
    *out = 0;
}

// The text between two tags, cut out of item. NULL if it isn't there.
static char *between(char *item, const char *open, const char *close)
{
    char *start = strstr(item, open), *end = start ? strstr(start, close) : NULL;
    if (!end) return NULL;
    *end = 0;
    return start + strlen(open);
}

// Copies the next sentence or line, and moves past it. False at the end.
static bool next_sentence(const char **text, char *out, size_t size)
{
    const char *p = *text;
    while (*p == ' ' || *p == '\n') p++;
    if (!*p) return false;
    size_t n = 0;
    while (p[n] && p[n] != '\n' && !(p[n] == ' ' && n && strchr(".!?", p[n - 1]))) n++;
    snprintf(out, size, "%.*s", (int)n, p);
    *text = p + n;
    return true;
}

// Copies the rest of a line.
static void copy_line(char *out, size_t size, const char *text)
{
    snprintf(out, size, "%.*s", (int)strcspn(text, "\n"), text);
}

// Whether this alert is for the line itself, not a bus route or a notice about everything.
static bool about_line(bool a_train, const char *title, const char *body)
{
    if (a_train) return find(title, "a-train") || find(body, "a-train commuter rail");
    const char *routes = find(body, "routes affected:");
    return routes && find(routes, "texrail");
}

static void describe(bool a_train, const char *title, const char *body, char *out, size_t size)
{
    char first[200], more[200] = "";
    if (a_train) {  // The title only says "A-train Delay".
        const char *p = find(body, "a-train commuter rail");
        if (p) p += strcspn(p, "\n");
        if (!p || !next_sentence(&p, first, sizeof(first))) {
            snprintf(out, size, "%s", title);
            return;
        }
        while (next_sentence(&p, more, sizeof(more)))
            if (find(more, "expect delays")) break;
            else more[0] = 0;
        snprintf(out, size, "%.199s%s%.110s", first, more[0] ? " " : "", more);
        return;
    }
    // Trinity Metro fills in a form: "Reason: ...", "Summary: ...", "Routes Affected: ..."
    const char *summary = strstr(body, "Summary:"), *reason = strstr(body, "Reason:");
    if (summary) {
        summary += strlen("Summary:");
        summary += strspn(summary, " \n");  // Its text is often on the next line.
        if (*summary && strncmp(summary, "Routes Affected:", 16)) {
            copy_line(out, size, summary);
            return;
        }
    }
    if (reason) {
        reason += strlen("Reason:");
        reason += strspn(reason, " ");
        copy_line(first, sizeof(first), reason);
        if (first[0]) {
            snprintf(out, size, "%.110s: %s", title, first);
            return;
        }
    }
    snprintf(out, size, "%s", title);
}

// Whether a sentence of a systemwide notice says this line, or everything, is disrupted.
static bool is_notice(const char *line, const char *sentence)
{
    char low[320];
    size_t n = 0;
    for (; sentence[n] && n + 1 < sizeof(low); n++) low[n] = (char)tolower((unsigned char)sentence[n]);
    low[n] = 0;
    bool everything = has_word(low, "all") && strstr(low, "service") && !strstr(low, "bus") && !strstr(low, "on-demand");
    return (find(low, line) || everything) && any_of(disrupted, low);
}

static bool find_notice(const char *line, const char *title, const char *body, char *out, size_t size)
{
    snprintf(out, size, "%s", title);
    if (is_notice(line, out)) return true;
    while (next_sentence(&body, out, size))
        if (is_notice(line, out)) return true;
    return false;
}

static void parse(char *reply, const option_t *options, time_t now, status_t *out)
{
    const char *line = option(options, "line");
    bool a_train = !strcmp(line, "A-train");
    char *item = strstr(reply, "<item>");
    if (!item) return;
    *item = 0;
    if (!strstr(reply, "<rss") || !strstr(reply, a_train ? "dcta.net" : "Trinity Metro")) return;
    *item = '<';

    static entry_t entries[MAX_ENTRIES];
    int count = 0;
    bool covered = false, back = false;  // covered: the feed reaches back far enough to say "nothing"
    status_level_t worst = STATUS_CLEAR;
    char as_of[sizeof(out->as_of)] = "";
    for (int number = 0; item; number++) {
        char *end = strstr(item, "</item>");
        if (!end) break;  // Cut off here: the badge only keeps the start of a long feed.
        *end = 0;
        char *next = strstr(end + 1, "<item>");
        // The last first, because each one is cut out of the item.
        char sent[32], *body = strstr(item, "<description>"), *title = strstr(item, "<title>"), *date = strstr(item, "<pubDate>");
        if (body) body = between(body, "<description>", "</description>");
        if (title) title = between(title, "<title>", "</title>");
        if (date) date = between(date, "<pubDate>", "</pubDate>");
        time_t at = date ? read_date(date, sent, sizeof(sent)) : 0;
        if (!at || (number == 0 && now - at > ABANDONED)) return;
        if (now - at >= DAY) {
            covered = true;
            break;
        }
        if (!title || !body) return;
        plain(title);
        plain(body);
        for (char *p = title; *p; p++) if (*p == '\n') *p = ' ';
        item = next;

        char text[sizeof(entries[0].text)];
        status_level_t level = STATUS_ALERT;
        if (about_line(a_train, title, body)) {
            // "TEXR948 is on time" is one train. "All TEXRail trains are on time" is the line.
            if (any_of(resolved, title) && find(title, line) && !any_of(unresolved, title)) {
                covered = back = true;
                break;  // Whatever came before is over.
            }
            if (any_of(resolved, title) && !any_of(disrupted, title)) continue;  // One train is on time again.
            describe(a_train, title, body, text, sizeof(text));
            bool stopped = any_of(suspended, title) || any_of(suspended, text);
            if (stopped) level = STATUS_SEVERE;
            // Trinity Metro's form is only for problems. DCTA's emails can also be plain news.
            else if (a_train && !any_of(disrupted, title) && !any_of(disrupted, text)) level = STATUS_MINOR;
            if (now - at >= RECENT && !stopped) continue;
        } else if (!find_notice(line, title, body, text, sizeof(text))) continue;

        if (level > worst) worst = level;
        if (!as_of[0]) snprintf(as_of, sizeof(as_of), "%s", sent);
        // Alerts are often sent twice, and A-train updates repeat the title with a new delay.
        char key[sizeof(entries[0].key)];
        snprintf(key, sizeof(key), "%.*s", (int)sizeof(key) - 1, a_train ? title : text);
        bool repeated = false;
        for (int i = 0; i < count; i++) if (!strcasecmp(entries[i].key, key)) repeated = true;
        if (repeated || count == MAX_ENTRIES) continue;
        entry_t *e = &entries[count++];
        memcpy(e->key, key, sizeof(key));
        memcpy(e->text, text, sizeof(text));
        e->level = level;
    }
    if (!count && !covered) return;  // It was cut off before it got a day back.

    // The worst first, then the newest: the screen only has room for two lines.
    for (int level = STATUS_SEVERE; level >= STATUS_MINOR; level--)
        for (int i = 0; i < count; i++)
            if ((int)entries[i].level == level) source_add(out, entries[i].text);
    snprintf(out->as_of, sizeof(out->as_of), "%s", as_of);
    if (worst == STATUS_SEVERE) source_set(out, worst, "SERVICE SUSPENDED");
    else if (worst == STATUS_ALERT) source_set(out, worst, "DELAYS OR CHANGES ON THE LINE");
    else if (worst == STATUS_MINOR) source_set(out, worst, "SERVICE NOTICE FOR THE LINE");
    else {
        char text[80];
        source_set(out, STATUS_CLEAR, "NO DISRUPTIONS REPORTED");
        snprintf(text, sizeof(text), back ? "%s trains are back on schedule." : "No recent %s rider alerts.", line);
        source_add(out, text);
    }
}

const source_t source_dfw_rail = {"DFW rail alerts", "Rail agency", "rider alerts from the last 24 hours", parse, SOURCE_TRAIN, true};
