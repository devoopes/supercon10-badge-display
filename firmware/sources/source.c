#include "source.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void source_read(const source_t *source, char *reply, const option_t *options, time_t now, status_t *out)
{
    memset(out, 0, sizeof(*out));
    source_set(out, STATUS_UNKNOWN, "STATUS UNAVAILABLE");
    if (reply) source->parse(reply, options, now, out);
}

void source_set(status_t *out, status_level_t level, const char *headline, ...)
{
    va_list values;
    va_start(values, headline);
    vsnprintf(out->headline, sizeof(out->headline), headline, values);
    va_end(values);
    out->level = level;
}

void source_add(status_t *out, const char *text)
{
    size_t used = strlen(out->text);
    snprintf(out->text + used, sizeof(out->text) - used, "%s%s", used ? " / " : "", text);
}

const char *option(const option_t *options, const char *key)
{
    for (; options->key; options++)
        if (!strcmp(options->key, key)) return options->value;
    return "";
}

bool in_list(const char *list, const char *item)
{
    size_t length = strlen(item);
    for (const char *p = list; *p;) {
        size_t n = strcspn(p, ",");
        if (n == length && !strncmp(p, item, n)) return true;
        p += n + (p[n] == ',');
    }
    return false;
}

bool has_word(const char *text, const char *word)
{
    size_t length = strlen(word);
    for (const char *at = strstr(text, word); length && at; at = strstr(at + 1, word)) {
        bool start = at == text || !isalnum((unsigned char)at[-1]);
        bool end = !isalnum((unsigned char)at[length]);
        if (start && end) return true;
    }
    return false;
}

void tidy(char *out, size_t size, const char *in)
{
    size_t used = 0;
    for (; *in && used + 1 < size; in++) {
        char c = isspace((unsigned char)*in) ? ' ' : *in;
        if (c == ' ' && (used == 0 || out[used - 1] == ' ')) continue;
        out[used++] = c;
    }
    while (used && out[used - 1] == ' ') used--;
    out[used] = 0;
}

void first_sentence(char *text)
{
    char *end = strstr(text, ". ");
    if (end) end[1] = 0;
}
