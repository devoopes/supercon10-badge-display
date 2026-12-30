#pragma once
// Status sources: where a screen's road or train status comes from. One .c file per source in
// this folder. CONTRIBUTING.md explains how to add one.
#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "status.h"

// A place's settings for its source, from config.yaml. Lists are joined with commas.
typedef struct { const char *key, *value; } option_t;

typedef struct {
    const char *service;  // "<service> could not be checked. Call ..."
    const char *agency;   // "<agency> report as of ...", when the source gives a time
    const char *note;     // Small print when it doesn't, e.g. "CTA alerts active now"
    // Reads a reply and fills in out with source_set() and source_add(). May modify reply.
    // If the reply isn't what you expect, just return: the badge then shows "status unavailable"
    // in red with the phone number. Never let an unexpected page look like "all clear".
    void (*parse)(char *reply, const option_t *options, time_t now, status_t *out);
    enum { SOURCE_ROAD, SOURCE_TRAIN } kind;  // Which picture goes beside it
    // The reply lists the newest first, so when it's over 128 KB the start is enough. parse() must cope with the cut.
    bool newest_first;
} source_t;

// Runs a source's parse(). reply is NULL if the download failed.
void source_read(const source_t *, char *reply, const option_t *options, time_t now, status_t *out);

// Helpers for the sources ----------------------------------------------------------------------
void source_set(status_t *out, status_level_t level, const char *headline, ...)
    __attribute__((format(printf, 3, 4)));
void source_add(status_t *out, const char *text);   // Adds to the details, after " / ". Cut to fit.
const char *option(const option_t *options, const char *key);  // "" if it isn't set
bool in_list(const char *list, const char *item);   // Whether a comma-separated list has this item
bool has_word(const char *text, const char *word);  // Whole words only: no "ICE" in "SERVICE"
void tidy(char *out, size_t size, const char *in);  // Collapses line breaks and runs of spaces
void first_sentence(char *text);                    // Cuts the text after its first sentence
