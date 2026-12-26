/* morse.c — C replacement for lib/morse.f90
 *
 * subroutine morse(msg, idat, n)
 *   Convert ASCII message to Morse code bit string.
 *   idat(250): 1=dit/dah element, 0=gap/space.
 *   n: count of valid elements written (Fortran 1-based = C cn).
 *
 * Fortran ABI: character hidden length appended after all explicit args.
 */
#include <stddef.h>
#include <string.h>

/* ic[j][0..nmax-1] = pattern; ic[j][20] = nmax.
 * j is 0-based: 0-9 → '0'-'9', 10-35 → 'A'-'Z', 36 → '/', 37 → ' '.
 * Each pattern ends with a trailing 0 (first dit of 3-dit letter gap);
 * the caller appends 2 more zeros to complete the 3-dit letter separator. */
static const signed char ic[38][21] = {
    /* '0' */ {1,1,1,0,1,1,1,0,1,1,1,0,1,1,1,0,1,1,1,0,20},
    /* '1' */ {1,0,1,1,1,0,1,1,1,0,1,1,1,0,1,1,1,0,0,0,18},
    /* '2' */ {1,0,1,0,1,1,1,0,1,1,1,0,1,1,1,0,0,0,0,0,16},
    /* '3' */ {1,0,1,0,1,0,1,1,1,0,1,1,1,0,0,0,0,0,0,0,14},
    /* '4' */ {1,0,1,0,1,0,1,0,1,1,1,0,0,0,0,0,0,0,0,0,12},
    /* '5' */ {1,0,1,0,1,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* '6' */ {1,1,1,0,1,0,1,0,1,0,1,0,0,0,0,0,0,0,0,0,12},
    /* '7' */ {1,1,1,0,1,1,1,0,1,0,1,0,1,0,0,0,0,0,0,0,14},
    /* '8' */ {1,1,1,0,1,1,1,0,1,1,1,0,1,0,1,0,0,0,0,0,16},
    /* '9' */ {1,1,1,0,1,1,1,0,1,1,1,0,1,1,1,0,1,0,0,0,18},
    /* 'A' */ {1,0,1,1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 6},
    /* 'B' */ {1,1,1,0,1,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* 'C' */ {1,1,1,0,1,0,1,1,1,0,1,0,0,0,0,0,0,0,0,0,12},
    /* 'D' */ {1,1,1,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0, 8},
    /* 'E' */ {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 2},
    /* 'F' */ {1,0,1,0,1,1,1,0,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* 'G' */ {1,1,1,0,1,1,1,0,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* 'H' */ {1,0,1,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0, 8},
    /* 'I' */ {1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 4},
    /* 'J' */ {1,0,1,1,1,0,1,1,1,0,1,1,1,0,0,0,0,0,0,0,14},
    /* 'K' */ {1,1,1,0,1,0,1,1,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* 'L' */ {1,0,1,1,1,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* 'M' */ {1,1,1,0,1,1,1,0,0,0,0,0,0,0,0,0,0,0,0,0, 8},
    /* 'N' */ {1,1,1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 6},
    /* 'O' */ {1,1,1,0,1,1,1,0,1,1,1,0,0,0,0,0,0,0,0,0,12},
    /* 'P' */ {1,0,1,1,1,0,1,1,1,0,1,0,0,0,0,0,0,0,0,0,12},
    /* 'Q' */ {1,1,1,0,1,1,1,0,1,0,1,1,1,0,0,0,0,0,0,0,14},
    /* 'R' */ {1,0,1,1,1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0, 8},
    /* 'S' */ {1,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 6},
    /* 'T' */ {1,1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 4},
    /* 'U' */ {1,0,1,0,1,1,1,0,0,0,0,0,0,0,0,0,0,0,0,0, 8},
    /* 'V' */ {1,0,1,0,1,0,1,1,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* 'W' */ {1,0,1,1,1,0,1,1,1,0,0,0,0,0,0,0,0,0,0,0,10},
    /* 'X' */ {1,1,1,0,1,0,1,0,1,1,1,0,0,0,0,0,0,0,0,0,12},
    /* 'Y' */ {1,1,1,0,1,0,1,1,1,0,1,1,1,0,0,0,0,0,0,0,14},
    /* 'Z' */ {1,1,1,0,1,1,1,0,1,0,1,0,0,0,0,0,0,0,0,0,12},
    /* '/' */ {1,1,1,0,1,0,1,0,1,1,1,0,1,0,0,0,0,0,0,0,14},
    /* ' ' */ {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 2},
};

/* Keep these punctuation mappings aligned with CwKeyer::kTable. */
static const char *extended_morse_code(unsigned char ch)
{
    switch (ch) {
    case '?': return "..--..";
    case ',': return "--..--";
    case '.': return ".-.-.-";
    case '=': return "-...-";
    case '+': return ".-.-.";
    case '-': return "-....-";
    case '@': return ".--.-.";
    case ':': return "---...";
    case '(': return "-.--.";
    case ')': return "-.--.-";
    case '"': return ".-..-.";
    case '\'': return ".----.";
    /* .-... is also the ITU WAIT prosign; here it represents '&' as requested. */
    case '&': return ".-...";
    case '!': return "-.-.--";
    case ';': return "-.-.-.";
    case '$': return "...-..-";
    case '_': return "..--.-";
    default: return NULL;
    }
}

static int encoded_morse_length(const char *pattern)
{
    int length = 0;
    for (const char *p = pattern; *p; ++p)
        length += (*p == '-') ? 4 : 2;  /* element plus its following gap */
    return length;
}

static void append_encoded_morse(int *idat, int *cn, const char *pattern)
{
    for (const char *p = pattern; *p; ++p) {
        idat[(*cn)++] = 1;
        if (*p == '-') {
            idat[(*cn)++] = 1;
            idat[(*cn)++] = 1;
        }
        idat[(*cn)++] = 0;  /* one-dit gap after each element, including the last */
    }
}

void morse_(const char *msg, int *idat, int *n, size_t msg_hidden_len)
{
    memset(idat, 0, 250 * sizeof(int));
    int cn = 6;  /* next write index (0-based), matches Fortran n=6 */

    for (size_t k = 0; k < msg_hidden_len; k++) {
        int jj = (unsigned char)msg[k];
        if (jj >= 97 && jj <= 122) jj -= 32;  /* lower → upper */

        int j = -1;
        if      (jj >= 48 && jj <= 57) j = jj - 48;   /* '0'-'9' → 0-9  */
        else if (jj >= 65 && jj <= 90) j = jj - 55;   /* 'A'-'Z' → 10-35 */
        else if (jj == 47)             j = 36;          /* '/'             */
        else if (jj == 32)             j = 37;          /* ' '             */

        if (j >= 0) {
            int nmax = ic[j][20];
            if (cn + nmax + 4 > 250) break;
            for (int i = 0; i < nmax; i++)
                idat[cn++] = ic[j][i];
        } else {
            const char *pattern = extended_morse_code((unsigned char)jj);
            if (!pattern) continue;  /* ignore characters with no supported Morse code */
            int nmax = encoded_morse_length(pattern);
            if (cn + nmax + 4 > 250) break;
            append_encoded_morse(idat, &cn, pattern);
        }
        idat[cn++] = 0;   /* 2-dit character separator (2 of 3) */
        idat[cn++] = 0;
    }

    /* Trailing word space: 4 zeros (pattern already ends with 0, total = 7) */
    for (int i = 0; i < 4; i++)
        idat[cn++] = 0;

    *n = cn;
}
