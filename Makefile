CC     := gcc
CFLAGS := -Wall -Wextra -Werror -O2 -g
BUILD  := build

$(BUILD)/minibox: src/minibox.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)

.PHONY: clean
