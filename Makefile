CC     := gcc
CFLAGS := -Wall -Wextra -Werror -O2 -g
LDLIBS := -lseccomp
BUILD  := build

$(BUILD)/minibox: src/minibox.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)

.PHONY: clean
