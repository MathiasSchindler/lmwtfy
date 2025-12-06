CC ?= gcc
CFLAGS_RELEASE ?= -O3 -march=native -flto -pipe -std=c11 -Wall -Wextra
CFLAGS_DEBUG ?= -Og -g -std=c11 -Wall -Wextra
CFLAGS ?= $(CFLAGS_RELEASE)
OBJS = wikiscanner.o scanner_util.o isbn_parse.o scanner_locator.o scanner_extract.o scanner_index.o scanner_template.o scanner_parser.o scanner_isbnconfig.o

all: wikiscanner

wikiscanner: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $<

clean:
	rm -f $(OBJS) wikiscanner

test: wikiscanner
	printf '==H==\n' | ./wikiscanner -parsetext > /dev/null
	! ./wikiscanner -isbnextract > /dev/null 2>&1

.PHONY: all clean debug release

release: CFLAGS=$(CFLAGS_RELEASE)
release: clean all

debug: CFLAGS=$(CFLAGS_DEBUG)
debug: clean all
