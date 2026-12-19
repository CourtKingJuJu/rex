#define _DEFAULT_SOURCE
#define _BSD_SOURCE
#define _GNU_SOURCE

#include <_string.h>
#include <stdio.h>
#include <fcntl.h>
#include <sys/_types/_ssize_t.h>
#include <sys/ttycom.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <stdlib.h>
#include <ctype.h>

#define REX_VERSION "0.0.1"
#define REX_TAB_STOP 8
#define REX_QUIT_TIMES 3

#define CTRL_KEY(k) ((k) & 0x1f)

enum rexKey {
    BACKSPACE = 127,
    ARROW_LEFT = 1000, // C Auto increments enums 
    ARROW_RIGHT,
    ARROW_UP,
    ARROW_DOWN,
    HOME_KEY,
    END_KEY,
    PAGE_UP,
    PAGE_DOWN,
    DELETE_KEY
};

enum rexHighlight {
    HL_NORMAL = 0,
    HL_STRING,
    HL_ML_COMMENT,
    HL_KEYWORD1, 
    HL_KEYWORD2,
    HL_COMMENT,
    HL_NUMBER,
    HL_MATCH
};

#define HL_HIGHLIGHT_NUMBERS (1<<0)
#define HL_HIGHLIGHT_STRINGS (1<<1)

struct rexSyntax {
    char *filetype;
    char **filematch;
    char **keywords;
    char *singleline_comment_start;
    char *multiline_comment_start;
    char *multiline_comment_end;
    int flags;
};
typedef struct erow {
    int idx;
    int size;
    int rsize;
    char *chars;
    char *render;
    unsigned char *hl;
    int hl_open_comment;
} erow;
struct rexConfig {
    int cx, cy;
    int rx;
    struct termios original_termios;
    int rowoff;
    int coloff;
    int numrows;
    erow *row;
    int screen_rows;
    int screen_cols;
    int dirty;
    char *filename;
    char status_msg[80];
    struct rexSyntax *syntax;
    time_t status_msg_time;
};

// Append buffer
struct abuf {
    char *b;
    int len;
};
#define ABUF_INIT {NULL, 0}

struct rexConfig R;

char *C_HL_extensions[] = {".c", ".h", ".cpp", NULL};
char *C_HL_keywords[] = {
    "switch", "if", "while", "for", "break", "continue", "return", "else",
    "struct", "union", "typedef", "static", "enum", "class", "case",
    "int|", "long|", "double|", "float|", "char|", "unsigned|", "signed|",
    "void|", NULL
};

struct rexSyntax HLDB[] = {
    {
        "c",
        C_HL_extensions,
        C_HL_keywords,
        "//", "/*", "*/",
        HL_HIGHLIGHT_NUMBERS | HL_HIGHLIGHT_STRINGS
    },
};

#define HLDB_ENTRIES (sizeof(HLDB) / sizeof(HLDB[0]))

void clean_up(const char *s);
void disable_raw_mode();
void enable_raw_mode();
int rexReadKey();
int getCursorPosition(int *cols, int *rows);
int getWinSize(int *cols, int *rows);
int rexRowCxToRx(erow *row, int cx);
void editorUpdateRow(erow *row);
void rexInsertRow(int at, char *s, size_t len);
void rexRowInsertChar(erow *row, int at, int c);
void rexInsertChar(int c);
void rexOpen(char *filename);
void abAppend(struct abuf *ab, const char *s, int len);
void abFree(struct abuf *ab);
void rexScroll();
void rexDrawRows(struct abuf *ab);
void rexDrawStatusBar(struct abuf *ab);
void rexDrawMessageBar(struct abuf *ab);
void rexRefreshScreen();
void rexSetStatusMessage(const char *fmt, ...);
void rexProcessKeyPress();
char *rexPrompt(char *prompt, void (*callback)(char *, int));
void initRex();

// Error Exit Logic.
void clean_up(const char *s){
    write(STDOUT_FILENO, "\x1b[2J", 4);
    write(STDOUT_FILENO, "\x1b[H", 3);

    perror(s);
    exit(1);
}

void disable_raw_mode() {
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &R.original_termios) == -1) clean_up("Error setting terminal back to normal");
}

void enable_raw_mode() {

    if (tcgetattr(STDIN_FILENO, &R.original_termios) == -1) clean_up("Error getting termios struct");
    
    atexit(disable_raw_mode);

    struct termios raw = R.original_termios;

    raw.c_lflag = raw.c_lflag & ~(ICANON | ECHO | ISIG | IEXTEN);  // local flags
    raw.c_iflag = raw.c_iflag & ~(IXON | ICRNL | BRKINT | INPCK | ISTRIP); // input flags
    raw.c_oflag = raw.c_oflag & ~(OPOST); // output flags
    raw.c_cflag = raw.c_cflag | ~(CS8); // control flags
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;

    if ( tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) clean_up("Error setting termios struct");
}

int rexReadKey() {
    int nread;
    char c;
    while ((nread = read(STDIN_FILENO, &c, 1)) != 1) {
        if (nread == -1 && errno != EAGAIN) clean_up("read error");
    }

    if (c == '\x1b') {
        char seq[3];

        if (read(STDIN_FILENO, &seq[0], 1) != 1) return '\x1b';
        if (read(STDIN_FILENO, &seq[1], 1) != 1) return '\x1b';

        if (seq[0] == '[') {
            if (seq[1] >= '0' && seq[1] <= '9'){ 
                if (read(STDIN_FILENO, &seq[2], 1) != 1) return '\x1b';
                if (seq[2] == '~') {
                    switch(seq[1]) {
                        case '1': return HOME_KEY;
                        case '3': return END_KEY;
                        case '4': return END_KEY;
                        case '5': return PAGE_UP;
                        case '6': return PAGE_DOWN;
                        case '7': return HOME_KEY;
                        case '8': return END_KEY;
                    }
                }
            } else {
                switch(seq[1]) {
                    case 'A': return ARROW_UP;
                    case 'B': return ARROW_DOWN;
                    case 'C': return ARROW_RIGHT;
                    case 'D': return ARROW_LEFT;
                    case 'H': return HOME_KEY;
                    case 'F': return END_KEY;
                }
            }
        } else if (seq[0] == 'O') {
            if (read(STDIN_FILENO, &seq[1], 1) != 1) return '\x1b';
            switch(seq[1]) {
                case 'H': return HOME_KEY;
                case 'F': return END_KEY;
            }
        }

        return '\x1b';
    } else {
        return c;
    }
}

int getCursorPosition(int *rows, int *cols) {
    char buf[32];
    unsigned int i = 0;
    
    if (write(STDOUT_FILENO, "\x1b[6n", 4) != 4) return -1;

    while (i < sizeof(buf) - 1){
        if (read(STDIN_FILENO, &buf[i], 1) != 1) break;
        if (buf[i] == 'R') break;
        i++;
    }
    buf[i] = '\0';


    if (buf[0] != '\x1b' || buf[1] != '[') return -1;
    if (sscanf(&buf[2], "%d;%d", rows, cols) != 2) return -1;

    return 0;
}

int getWinSize(int *cols, int *rows) {
    struct winsize ws;

    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0) {
        if (write(STDOUT_FILENO, "\x1b[999C\x1b[999B", 12) != 12) return -1;
        return getCursorPosition(rows, cols);
    } else {
        *cols = ws.ws_col;
        *rows = ws.ws_row;
        return 0;
    }
     
}

int is_separator(int c) {
    return isspace(c) || c == '\0' || strchr(",.()+-/*=~%<>[];", c) != NULL;
}

void rexUpdateSyntax(erow *row) {
    row->hl = realloc(row->hl, row->rsize);
    memset(row->hl, HL_NORMAL, row->rsize);

    if (R.syntax == NULL) return;

    char **keywords = R.syntax->keywords;

    char *scs = R.syntax->singleline_comment_start;
    char *mcs = R.syntax->multiline_comment_start;
    char *mce = R.syntax->multiline_comment_end;

    int scs_len = scs ? strlen(scs) : 0;
    int mcs_len = mcs ? strlen(mcs) : 0;
    int mce_len = mce ? strlen(mce) : 0;

    int prev_sep = 1;
    int in_string = 0;
    int in_comment = (row->idx > 0 && R.row[row->idx - 1].hl_open_comment);

    int i = 0;
    while (i < row->rsize) {
        char c = row->render[i];
        unsigned char prev_hl = (i > 0) ? row->hl[i - 1] : HL_NORMAL;

        if (scs_len && !in_string && !in_comment) {
            if (!strncmp(&row->render[i], scs, scs_len)) {
                memset(&row->hl[i], HL_COMMENT, row->rsize - i);
                break;
            }
        }

        if (mcs_len && mce_len && !in_string) {
            if (in_comment) {
                row->hl[i] = HL_ML_COMMENT;
                if(!strncmp(&row->render[i], mce, mce_len)) {
                    memset(&row->hl[i], HL_COMMENT, mce_len);
                    i += mce_len;
                    in_comment = 0;
                    prev_sep = 1;
                    continue;
                } else {
                    i++;
                    continue;
                }
            } else if (!strncmp(&row->render[i], mcs, mcs_len)) {
                memset(&row->hl[i], HL_ML_COMMENT, mcs_len);
                i += mcs_len;
                in_comment = 1;
                continue;
            }
        }

        if (R.syntax->flags & HL_HIGHLIGHT_STRINGS) {
            if (in_string) {
              row->hl[i] = HL_STRING;
              if (c == '\\' && i + 1 < row->rsize) {
                row->hl[i + 1] = HL_STRING;
                i += 2;
                continue;
              }
              if (c == in_string) in_string = 0;
              i++;
              prev_sep = 1;
              continue;
            } else {
              if (c == '"' || c == '\'') {
                in_string = c;
                row->hl[i] = HL_STRING;
                i++;
                continue;
              }
            }
        }

        if (R.syntax->flags & HL_HIGHLIGHT_NUMBERS) {
            if ((isdigit(c) && (prev_sep || prev_hl == HL_NUMBER)) ||
                (c == '.' && prev_hl == HL_NUMBER)) {
                row->hl[i] = HL_NUMBER;
                i++;
                prev_sep = 0;
                continue;
            }
        }

        if (prev_sep) {
            int j;
            for (j = 0; keywords[j]; j++) {
                int klen = strlen(keywords[j]);
                int kw2 = keywords[j][klen - 1] == '|';
                if (kw2) klen--;

                if (!strncmp(&row->render[i], keywords[j], klen) && 
                        is_separator(row->render[i + klen])) {
                    memset(&row->hl[i], kw2 ? HL_KEYWORD2 : HL_KEYWORD1, klen);
                    i += klen;
                    break;
                } 
            }
            if (keywords[j] != NULL) {
                prev_sep = 0;
                continue;
            }  
        }

        prev_sep = is_separator(c);
        i++;
    }

    int changed = (row->hl_open_comment != in_comment);
    row->hl_open_comment = in_comment;
    if (changed && row->idx + 1 < R.numrows)
        rexUpdateSyntax(&R.row[row->idx + 1]);
}

int rexSyntaxToColor(int hl) {
    switch (hl) {
        case HL_STRING: return 35;
        case HL_KEYWORD1: return 33;
        case HL_KEYWORD2: return 32;
        case HL_COMMENT:
        case HL_ML_COMMENT: return 36;
        case HL_NUMBER: return 31;
        case HL_MATCH: return 34;
        default: return 37;
    }
}

void rexSelectSyntaxHighlight() {
    R.syntax = NULL;
    if (R.filename == NULL) return;

    char *ext = strrchr(R.filename, '.');

    for (unsigned int j = 0; j < HLDB_ENTRIES; j++) {
        struct rexSyntax *s = &HLDB[j];
        unsigned int i = 0;
        while (s->filematch[i]) {
            int is_ext = (s->filematch[i][0] == '.');
            if ((is_ext && ext && !strcmp(ext, s->filematch[i])) || 
                (!is_ext && strstr(R.filename, s->filematch[i]))) {
                R.syntax = s;

                int filerow;
                for (filerow = 0; filerow < R.numrows; filerow++) {
                    rexUpdateSyntax(&R.row[filerow]);
                }

                return;
            }
            i++;
        }
    }
}

int rexRowCxToRx(erow *row, int cx) {
    int rx = 0;
    int j;
    for (j = 0; j < cx; j++) {
        if (row->chars[j] == '\t')
            rx += (REX_TAB_STOP - 1) - (rx % REX_TAB_STOP);
        rx++;
    }
    return rx;
}

int rexRowRxToCx(erow *row, int rx) {
    int cur_rx = 0;
    int cx;
    for (cx = 0; cx < row->size; cx++) {
        if (row->chars[cx] == '\t')
            cur_rx += (REX_TAB_STOP - 1) - (cur_rx % REX_TAB_STOP);
        cur_rx++;

        if (cur_rx > rx) return cx;
    }
    return cx;
}

void editorUpdateRow(erow *row) {
    int tabs = 0;
    int j;
    for (j = 0; j < row->size; j++)
        if (row->chars[j] == '\t') tabs++;
    
    free(row->render);
    row->render = malloc(row->size + tabs*(REX_TAB_STOP - 1) + 1);

    int idx = 0;
    for (j = 0; j < row->size; j++) {
        if (row->chars[j] == '\t') {
            row->render[idx++] = ' ';
            while (idx % REX_TAB_STOP != 0) row->render[idx++] = ' ';
        } else {
            row->render[idx++] = row->chars[j];
        }
    }
    row->render[idx] = '\0';
    row->rsize = idx;

    rexUpdateSyntax(row);
}

void rexInsertRow(int at, char *s, size_t len) {
    if (at < 0 || at > R.numrows) return;

    R.row = realloc(R.row, sizeof(erow) * (R.numrows + 1));
    memmove(&R.row[at + 1], &R.row[at], sizeof(erow) * (R.numrows - at));
    for  (int j = at + 1; j <= R.numrows; j++) R.row[j].idx++;

    R.row[at].idx = at;

    R.row[at].size = len;
    R.row[at].chars = malloc(len + 1);
    memcpy(R.row[at].chars, s, len);
    R.row[at].chars[len] = '\0';

    R.row[at].rsize = 0;
    R.row[at].render = NULL;
    R.row[at].hl = NULL;
    R.row[at].hl_open_comment = 0;
    editorUpdateRow(&R.row[at]);

    R.numrows++;
    R.dirty++;
}

void rexInsertNewLine() {
    if (R.cx == 0) {
        rexInsertRow(R.cy, "", 0);
    } else {
        erow *row = &R.row[R.cy];
        rexInsertRow(R.cy + 1, &row->chars[R.cx], row->size - R.cx);
        row = &R.row[R.cy];
        row->size = R.cx;
        row->chars[row->size] = '\0';
        editorUpdateRow(row);
    }
    R.cy++;
    R.cx = 0;
}

void rexFreeRow(erow *row) {
    free(row->render);
    free(row->chars);
    free(row->hl);
}

void rexDelRow(int at) {
    if (at < 0 || at >= R.numrows) return;
    rexFreeRow(&R.row[at]);
    memmove(&R.row[at], &R.row[at + 1], sizeof(erow) * (R.numrows - at - 1));
    for (int j = at; j < R.numrows - 1; j++) R.row[j].idx--;
    R.numrows--;
    R.dirty++;
}

void rexRowInsertChar(erow *row, int at, int c) {
    if (at < 0 || at > row->size) at = row->size;
    row->chars = realloc(row->chars, row->size + 2);
    memmove(&row->chars[at + 1], &row->chars[at], row->size - at + 1);
    row->size++;
    row->chars[at] = c;
    editorUpdateRow(row); 
    R.dirty++;
}

void rexRowAppendString(erow *row, char *s, size_t len) {
    row->chars = realloc(row->chars, row->size + len + 1);
    memcpy(&row->chars[row->size], s, len);
    row->size += len;
    row->chars[row->size] = '\0';
    editorUpdateRow(row);
    R.dirty++;
}

void rexRowDelChar(erow *row, int at) {
    if (at < 0 || at >= row->size) return;
    memmove(&row->chars[at], &row->chars[at + 1], row->size - at);
    row->size--;
    editorUpdateRow(row);
    R.dirty++;
}

void rexInsertChar(int c) {
    if (R.cy == R.numrows) {
        rexInsertRow(R.numrows, " ", 0);
    }
    rexRowInsertChar(&R.row[R.cy], R.cx, c);
    R.cx++;
}

void rexDelChar() {
    if (R.cy == R.numrows) return;
    if (R.cx == 0 && R.cy == 0) return;

    erow *row = &R.row[R.cy];
    if (R.cx > 0) {
        rexRowDelChar(row, R.cx -1);
        R.cx--;
    } else {
        R.cx = R.row[R.cy - 1].size;
        rexRowAppendString(&R.row[R.cy - 1], row->chars, row->size);
        rexDelRow(R.cy);
        R.cy--;
    }
}

char *rexRowsToString(int *buflen) {
    int totlen = 0;
    int j;
    for (j =0; j < R.numrows; j++)
        totlen += R.row[j].size + 1;
    *buflen = totlen;

    char *buf = malloc(totlen);
    char *p = buf;
    for (j = 0; j < R.numrows; j++) {
        memcpy(p, R.row[j].chars, R.row[j].size);
        p += R.row[j].size;
        *p = '\n';
        p++;
    }

    return buf;
}

void rexOpen(char *filename) {
    free(R.filename);
    R.filename = strdup(filename);

    rexSelectSyntaxHighlight();

    FILE *fp = fopen(filename, "r");
    if (!fp) clean_up("fopen");

    char *line = NULL;
    size_t linecap = 0;
    ssize_t linelen = 13;
    while ((linelen = getline(&line, &linecap, fp)) != -1) {
        while (linelen > 0 && (line[linelen - 1] == '\n' || line[linelen - 1] == '\r'))
            linelen--;
        rexInsertRow(R.numrows, line, linelen);
    }
    free(line);
    fclose(fp);
    R.dirty = 0;
}

void rexSave() {
    if (R.filename == NULL) {
        R.filename = rexPrompt("Save as: %s", NULL);
        if (R.filename == NULL) {
            rexSetStatusMessage("Save aborted");
            return;
        }
        rexSelectSyntaxHighlight();
    }

    int len;
    char *buf = rexRowsToString(&len);

    int fd = open(R.filename, O_RDWR | O_CREAT, 0644);
    if (fd != -1) {
        if (ftruncate(fd, len) != -1) {
            if (write(fd, buf, len) == len) {
                close(fd);
                free(buf);
                R.dirty = 0;
                rexSetStatusMessage("%d bytes written to disk", len);
                return;
            }
        }
        close(fd);
    }
    free(buf);
    rexSetStatusMessage("Can't save I/O error: %s", strerror(errno));
}

void rexFindCallback(char *query, int key) {
    static int last_match = -1;
    static int direction = 1;

    static int saved_hl_line;
    static char *saved_hl = NULL;

    if (saved_hl) {
        memcpy(R.row[saved_hl_line].hl, saved_hl, R.row[saved_hl_line].rsize);
        free(saved_hl);
        saved_hl = NULL;
    }

    if (key == '\r' || key == '\x1b') {
        last_match = -1;
        direction = 1;
        return;
    } else if (key == ARROW_RIGHT || key == ARROW_DOWN) {
        direction = 1;
    } else if (key == ARROW_LEFT || key == ARROW_UP) {
        direction = -1;
    } else {
        last_match = -1;
        direction = 1;
    }

    if (last_match == -1) direction = 1;
    int current = last_match;
    int i;
    for (i = 0; i < R.numrows; i++) {
        current += direction;
        if (current == -1) current = R.numrows - 1;
        else if (current == R.numrows) current = 0;

        erow *row = &R.row[current];
        char *match = strstr(row->render, query);
        if (match) {
            last_match = current;
            R.cy = current;
            R.cx = rexRowRxToCx(row, match - row->render);
            R.rowoff = R.numrows;

            saved_hl_line = current;
            saved_hl = malloc(row->rsize);
            memcpy(saved_hl, row->hl, row->rsize);
            memset(&row->hl[match - row->render], HL_MATCH, strlen(query));
            break;
        }
    }
}

void rexFind() {
    int saved_cx = R.cx;
    int saved_cy = R.cy;
    int saved_coloff = R.coloff;
    int saved_rowoff = R.rowoff;

    char *query = rexPrompt("search: %s (ESC/Arrows/Enter)", rexFindCallback);

    if (query) {
        free(query);
    } else {
        R.cx = saved_cx;
        R.cy = saved_cy;
        R.coloff = saved_coloff;
        R.rowoff = saved_rowoff;
    }
}
void abAppend(struct abuf *ab, const char *s, int len){
    char *new = realloc(ab->b, ab->len + len);

    if (new == NULL) return; // This lets us allocate a new string mem without destroying ab
    memcpy(&new[ab->len], s, len); 
    ab->b = new; //ab->b points to freed memory until resigned could create dangling pointer.
    ab->len += len;
}

void abFree(struct abuf *ab) {
    free(ab->b);
}

void rexScroll() {
    R.rx = 0;
    if (R.cy < R.numrows) {
        R.rx = rexRowCxToRx(&R.row[R.cy], R.cx);
    }

    if (R.cy < R.rowoff) {
        R.rowoff = R.cy;
    }
    if (R.cy >= R.rowoff + R.screen_rows) {
        R.rowoff = R.cy - R.screen_rows + 1;
    }
    if (R.rx < R.coloff) {
        R.coloff = R.rx;
    }
    if (R.rx >= R.coloff + R.screen_cols) {
        R.coloff = R.rx - R.screen_cols + 1;
    }
}

void rexDrawRows(struct abuf *ab){
    int y;
    for (y = 0; y < R.screen_rows; y++) {
        int filerow = y + R.rowoff;
        if (filerow >= R.numrows) {
            if (R.numrows == 0 && y == R.screen_rows / 3) {
                char welcome[80];
                int welcome_len = snprintf(welcome, sizeof(welcome), "Rex Editor -- Version %s", REX_VERSION);
                if (welcome_len > R.screen_cols) welcome_len = R.screen_cols;
                int padding = (R.screen_cols - welcome_len) / 2;
                if (padding) {
                    abAppend(ab, "~", 1);
                    padding--;
                }
                while (padding--) abAppend(ab, " ", 1);
                abAppend(ab, welcome, welcome_len);
            } else {
                abAppend(ab, "~", 1);
            }
        } else {
            int len = R.row[filerow].rsize - R.coloff;
            if (len < 0) len = 0;
            if (len > R.screen_cols) len = R.screen_cols;
            char *c = &R.row[filerow].render[R.coloff];
            unsigned char *hl = &R.row[filerow].hl[R.coloff];
            int current_color = -1;
            int j;
            for (j = 0; j < len; j++) {
                if (iscntrl(c[j])) {
                    char sym = (c[j] <= 26) ? '@' + c[j] : '?';
                    abAppend(ab, "\x1b[7m", 4);
                    abAppend(ab, &sym, 1);
                    abAppend(ab, "\x1b[m", 3);
                    if (current_color != -1) {
                        char buf[16];
                        int clen = snprintf(buf, sizeof(buf), "\x1b[%dm", current_color);
                        abAppend(ab, buf, clen);
                    }
                } else if (hl[j] == HL_NORMAL) {
                    if (current_color != -1) {
                        abAppend(ab, "\x1b[39m", 5);
                        current_color = -1;
                    }
                    abAppend(ab, &c[j], 1);
                } else {
                    int color = rexSyntaxToColor(hl[j]);
                    if (color != current_color) {
                        current_color = color;
                        char buf[16];
                        int clen = snprintf(buf, sizeof(buf), "\x1b[%dm", color);
                        abAppend(ab, buf, clen);
                    }
                    abAppend(ab, &c[j], 1);
                }
            }
            abAppend(ab, "\x1b[39m", 5);
        }

        abAppend(ab, "\x1b[K", 3);
        abAppend(ab, "\r\n", 2);
    }
}

void rexDrawStatusBar(struct abuf *ab) {
    abAppend(ab, "\x1b[7m", 4);
    char status[80], rstatus[80];
    int len = snprintf(status, sizeof(status), "%.20s - %d lines %s", 
        R.filename ? R.filename : "No Name", R.numrows, 
        R.dirty ? "(modified)" : "");
    int rlen = snprintf(rstatus, sizeof(rstatus), "%s | %d%d",
        R.syntax ? R.syntax->filetype : "no ft", R.cy + 1, R.numrows);
    if (len > R.screen_cols) len = R.screen_cols;
    abAppend(ab, status, len);
    while (len < R.screen_cols){
        if (R.screen_cols - len == rlen) {
            abAppend(ab, rstatus, rlen);
            break;
        } else {
            abAppend(ab, " ", 1);
            len++;
        }
    }
    abAppend(ab, "\x1b[m", 3);
    abAppend(ab, "\r\n", 2);
}

void rexDrawMessageBar(struct abuf *ab) {
    abAppend(ab, "\x1b[K", 3);
    int msglen = strlen(R.status_msg);
    if (msglen > R.screen_cols) msglen = R.screen_cols;
    if (msglen && time(NULL) - R.status_msg_time < 5)
        abAppend(ab, R.status_msg, msglen);
}

void rexRefreshScreen() {
    rexScroll();

    struct abuf ab = ABUF_INIT;

    abAppend(&ab, "\x1b[?25l", 6);
    abAppend(&ab, "\x1b[H", 3);

    rexDrawRows(&ab);
    rexDrawStatusBar(&ab);
    rexDrawMessageBar(&ab);

    char buf[32];
    snprintf(buf, sizeof(buf), "\x1b[%d;%dH", (R.cy - R.rowoff) + 1, 
                                              (R.rx - R.coloff) + 1);
    abAppend(&ab, buf, strlen(buf));

    abAppend(&ab, "\x1b[?25h", 6);

    write(STDOUT_FILENO, ab.b, ab.len);
    abFree(&ab);
}

void rexSetStatusMessage(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(R.status_msg, sizeof(R.status_msg), fmt, ap);
    va_end(ap);
    R.status_msg_time = time(NULL);
}

char *rexPrompt(char *prompt, void (*callback)(char *, int)) {
    size_t bufsize = 128;
    char *buf = malloc(bufsize);

    size_t buflen = 0;
    buf[0] = '\0';

    while (1) {
        rexSetStatusMessage(prompt, buf);
        rexRefreshScreen();

        int c = rexReadKey();
        if (c == DELETE_KEY || c == CTRL_KEY('h') || c == BACKSPACE ) {
            if (buflen != 0) buf[--buflen] = '\0';
        } else if (c == '\x1b') {
            rexSetStatusMessage("");
            if (callback) callback(buf, c);
            free(buf);
            return NULL;
        } else if (c == '\r') {
            if (buflen != 0) {
                rexSetStatusMessage("");
                return buf;
            }
        } else if (!iscntrl(c) && c < 128) {
            if (buflen == bufsize - 1) {
                bufsize *= 2;
                if (callback) callback(buf, c);
                buf = realloc(buf, bufsize);
            }
            buf[buflen++] = c;
            buf[buflen] = '\0';
        }

        if (callback) callback(buf, c);
    }
}

void rexMoveCursor(int key) {
    erow *row = (R.cy >= R.numrows) ? NULL : &R.row[R.cy];

    switch(key) {
        case ARROW_UP:
            if (R.cy != 0) {
                R.cy--;
            }
            break;
        case ARROW_LEFT:
            if (R.cx != 0) {
                R.cx--;
            } else if (R.cy > 0) {
                R.cy--;
                R.cx = R.row[R.cy].size;
            }
            break;
        case ARROW_DOWN:
            if (R.cy != R.numrows) {
                R.cy++;
            }
            break;
        case ARROW_RIGHT: 
            if (row && R.cx < row->size) {
                R.cx++;
            } else if (row && R.cx == row->size) {
                R.cy++;
                R.cx = 0;
            }
            break;
    }

    row = (R.cy >= R.numrows) ? NULL : &R.row[R.cy];
    int rowlen = row ? row->size : 0;
    if (R.cx > rowlen) {
        R.cx = rowlen;
    }
}

void rexProcessKeyPress() {
    static int quit_times = REX_QUIT_TIMES; 

    int c = rexReadKey();
    
    switch (c) {
        case '\r':
            rexInsertNewLine();
            break;

        case CTRL_KEY('k'):
        if (R.dirty && quit_times > 0) {
            rexSetStatusMessage("WARNING!!! File has unsaved changes. "
            "Press Ctrl-K %d more times to quit.", quit_times);
            quit_times--;
            return;
        }
            write(STDOUT_FILENO, "\x1b[2J", 4);
            write(STDOUT_FILENO, "\x1b[H", 3);
            exit(0);
            break;
        
        case CTRL_KEY('s'):
            rexSave();
            break; 
            
        case HOME_KEY:
            R.cx = 0;
            break;

        case END_KEY:
            if (R.cy < R.numrows)
                R.cx = R.row[R.cy].size;
            break;
        
        case BACKSPACE:
        case CTRL_KEY('h'):
        case DELETE_KEY:
            if (c == DELETE_KEY) rexMoveCursor(ARROW_RIGHT);
            rexDelChar();
            break;

        case CTRL_KEY('f'):
            rexFind();
            break;

        case PAGE_UP:
        case PAGE_DOWN:
            { 
                if (c == PAGE_UP) {
                    R.cy = R.rowoff;
                } else if (c == PAGE_DOWN) {
                    R.cy = R.rowoff + R.screen_rows - 1;
                    if (R.cy > R.numrows) R.cy = R.numrows;
                }

                int times = R.screen_rows;
                while (times--)
                    rexMoveCursor(c == PAGE_UP ? ARROW_UP : ARROW_DOWN);
            } 
            break;

        case ARROW_DOWN:
        case ARROW_UP:
        case ARROW_RIGHT:
        case ARROW_LEFT:
            rexMoveCursor(c);
            break;
        
        case CTRL_KEY('l'):
        case '\x1b':
            break;

        default:
            rexInsertChar(c);
            break;
    }

    quit_times = REX_QUIT_TIMES;
}

void initRex() {
    R.cx = 0;
    R.cy = 0;
    R.rx = 0;
    R.rowoff = 0;
    R.coloff = 0;
    R.numrows = 0;
    R.row = NULL;
    R.dirty = 0;
    R.filename = NULL;
    R.status_msg[0] = '\0';
    R.status_msg_time = 0;
    R.syntax = NULL;

    if (getWinSize(&R.screen_cols, &R.screen_rows) == -1) clean_up(("getWinSize Error"));  
    R.screen_rows -= 2; 
}

int main(int argc, char *argv[]) {
    enable_raw_mode();
    initRex();
    if (argc >= 2) {
        rexOpen(argv[1]);
    }

    rexSetStatusMessage("HELP: Ctrl-K = quit | Ctrl-S = Save | Ctrl-F = find");

    while (1) { 
        rexRefreshScreen();
        rexProcessKeyPress();
    }

    return 0;
}
