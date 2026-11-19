#include "airngin_diag_text.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void esc(const char *in, size_t n, const char *expect)
{
    char out[256]; size_t used = 0;
    airngin_text_escape(in, n, out, sizeof(out), &used);
    if (strcmp(out, expect) != 0 || used != n) { fprintf(stderr, "got [%s] want [%s]\n", out, expect); assert(0); }
}

int main(void)
{
    esc("user123", 7, "user123");
    esc("abc123 ", 7, "abc123 ");                             /* a trailing space is visible as the last char before the closing quote */
    esc("abc\r\n", 5, "abc\\r\\n");                            /* CRLF can never execute on the terminal */
    esc("a\tb", 3, "a\\tb");
    esc("a\\b", 3, "a\\\\b");                                  /* a literal backslash is distinguishable from an escape */
    esc("x\0y", 3, "x\\x00y");                                 /* embedded NUL */
    esc("\x1b[2J", 4, "\\x1B[2J");                              /* terminal escape sequence neutralized */
    esc("caf\xc3\xa9", 5, "caf\\xC3\\xA9");                     /* UTF-8 bytes shown, not interpreted */
    esc("\x7f", 1, "\\x7F");
    esc("", 0, "");

    /* bounded: never writes past the buffer, never splits an escape, reports what fit */
    char small[8]; size_t used = 0;
    size_t n = airngin_text_escape("ab\r\ncd", 6, small, sizeof(small), &used);   /* a b \r \n = 6 chars, next 'c' needs 1 -> 7 + NUL */
    assert(n < sizeof(small) && small[n] == '\0' && used <= 6);
    char tiny[3]; n = airngin_text_escape("\x01\x02", 2, tiny, sizeof(tiny), &used);
    assert(n == 0 && used == 0 && tiny[0] == '\0');                                /* \xNN (4 chars) does not fit in 3 */
    assert(airngin_text_escape("a", 1, tiny, 0, &used) == 0 && used == 0);

    /* chunking contract used by the raw payload dump: consumed bytes add up to the whole input */
    const char *doc = "{\"k\":\"v\r\n\"}\x01";
    size_t len = strlen(doc), off = 0, total = 0; char chunk[12];
    while (off < len) {
        size_t c = 0; airngin_text_escape(doc + off, len - off, chunk, sizeof(chunk), &c);
        assert(c > 0); off += c; total += c;
    }
    assert(total == len);

    /* Long, explicitly-sized input (including NULs) is completely consumed by
     * the same bounded 128-byte chunks used by airngin_diag_print_buffer(). */
    unsigned char long_input[4096];
    for (size_t i = 0; i < sizeof(long_input); ++i) long_input[i] = (unsigned char)(i & 0xffU);
    long_input[7] = 0;
    off = 0;
    while (off < sizeof(long_input)) {
        const size_t input = sizeof(long_input) - off > 128U ? 128U : sizeof(long_input) - off;
        char line[513];
        size_t consumed = 0;
        const size_t written = airngin_text_escape((const char *)long_input + off, input,
                                                   line, sizeof(line), &consumed);
        assert(consumed == input);
        assert(written <= 512U && line[written] == '\0');
        off += consumed;
    }
    assert(off == sizeof(long_input));

    char hex[64]; const unsigned char bytes[] = {0x75, 0x73, 0x0D, 0x0A, 0xFF};
    assert(airngin_text_hex(bytes, 5, hex, sizeof(hex)) == 5 && strcmp(hex, "75 73 0D 0A FF") == 0);
    char h2[8]; assert(airngin_text_hex(bytes, 5, h2, sizeof(h2)) < 5 && h2[strlen(h2)] == '\0');   /* bounded */
    assert(airngin_text_hex(bytes, 0, hex, sizeof(hex)) == 0 && hex[0] == '\0');

    puts("diagnostic text helper tests passed");
    return 0;
}
