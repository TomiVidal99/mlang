CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -O2 -Iinclude -Ivendor
LDFLAGS = 

TARGET = build/mlang
SRCS = $(wildcard src/*.c) $(wildcard vendor/*.c)
OBJS = $(patsubst %.c, build/%.o, $(SRCS))

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

build/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf build

.PHONY: all clean
