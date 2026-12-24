// Runs one status source on a saved reply, for tests/run.
// Usage: source_test <source> <reply file> <unix time> [key=value ...]
// Prints the level, headline, source's time and details, one per line.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sources.h"  // Written by tests/run: the list of sources.

int main(int argc, char **argv)
{
    static const char *const levels[] = {"unknown", "clear", "minor", "alert", "severe"};
    if (argc < 4) return 2;
    const source_t *source = NULL;
    for (unsigned i = 0; i < sizeof(all_sources) / sizeof(all_sources[0]); i++)
        if (!strcmp(all_sources[i].name, argv[1])) source = all_sources[i].source;
    FILE *file = fopen(argv[2], "rb");
    if (!source || !file) return 2;
    fseek(file, 0, SEEK_END);
    size_t size = ftell(file);
    rewind(file);
    char *reply = malloc(size + 1);
    reply[fread(reply, 1, size, file)] = 0;
    fclose(file);
    option_t options[16] = {0};
    for (int i = 0; i < argc - 4 && i < 15; i++) {
        char *equals = strchr(argv[4 + i], '=');
        if (!equals) return 2;
        *equals = 0;
        options[i] = (option_t){argv[4 + i], equals + 1};
    }
    status_t status;
    source_read(source, reply, options, atol(argv[3]), &status);
    free(reply);
    printf("%s\n%s\n%s\n%s\n", levels[status.level], status.headline, status.as_of, status.text);
    return 0;
}
