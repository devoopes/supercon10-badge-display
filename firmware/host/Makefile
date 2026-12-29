# Builds the drawing code for this computer: preview (used by ../../screen) and source_test (used by
# ../../tests/run). Needs ESP-IDF for cJSON.
IDF_PATH ?= $(HOME)/esp/esp-idf-v5.5.2
CJSON = $(IDF_PATH)/components/json/cJSON
FLAGS = -O2 -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations -D_GNU_SOURCE -I../main -I../sources -I../layouts -I../extras -Iplaces -I$(CJSON)
STATUS = $(wildcard ../sources/*.c) $(CJSON)/cJSON.c
DRAW = ../main/render.c ../main/weather.c ../main/alerts.c ../main/moon.c ../main/meteors.c ../main/fonts.c $(wildcard ../layouts/*.c ../extras/*.c)
HEADERS = $(wildcard ../main/*.h ../sources/*.h ../layouts/*.h ../extras/*.h)

preview: preview.c places $(DRAW) $(STATUS) $(HEADERS)
	$(CC) $(FLAGS) -o $@ preview.c places/places.c $(DRAW) $(STATUS) -lm

source_test: source_test.c $(STATUS) $(HEADERS)
	$(CC) $(FLAGS) -g -fsanitize=address,undefined -o $@ source_test.c $(STATUS)

# The same drawing code with memory checks, and the example places. Used by ../../tests/screens.
screens_test: preview.c places-test $(DRAW) $(STATUS) $(HEADERS)
	$(CC) $(subst -Iplaces,-Iplaces-test,$(FLAGS)) -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o $@ preview.c places-test/places.c $(DRAW) $(STATUS) -lm

places-test: FORCE
	@BADGE_CONFIG=../../config.example.yaml ../../badge-config preview places-test

# Always checked, because config.yaml is outside the repo. It only writes what changed.
places: FORCE
	@../../badge-config preview places

FORCE:
clean:
	rm -rf preview source_test screens_test places places-test
.PHONY: clean FORCE
