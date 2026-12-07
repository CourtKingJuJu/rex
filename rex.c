#include <_string.h>
#include <stdio.h>
#include <sys/ttycom.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/ioctl.h>
#include <stdlib.h>
#include <ctype.h>

#define REX_VERSION "0.0.1"
#define CTRL_KEY(k) ((k) & 0x1f)

struct rexConfig {
    int cx, cy;
    struct termios original_termios;
    int screen_rows;
    int screen_cols;
};

// Append buffer
struct abuf {
    char *b;
    int len;
};
#define ABUF_INIT {NULL, 0}

struct rexConfig R;


void clean_up(const char *s);
void disable_raw_mode();
void enable_raw_mode();
char rexReadKey();
int getCursorPosition(int *cols, int *rows);
int getWinSize(int *cols, int *rows);
void abAppend(struct abuf *ab, const char *s, int len);
void abFree(struct abuf *ab);
void rexDrawRows(struct abuf *ab);
void rexRefreshScreen();
void rexProcessKeyPress();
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
    raw.c_cc[VTIME] = 100;

    if ( tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) clean_up("Error setting termios struct");
}

char rexReadKey() {
    int nread;
    char c;
    while ((nread = read(STDIN_FILENO, &c, 1)) != 1) {
        if (nread == -1 && errno != EAGAIN) clean_up("read error");
    }
    return c;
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

void rexDrawRows(struct abuf *ab){
    int y;
    for (y = 0; y < R.screen_rows; y++) {
        if (y == R.screen_rows / 3) {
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

        abAppend(ab, "\x1b[K", 3);
        if (y < R.screen_rows - 1) {
           abAppend(ab, "\r\n", 2);
        }
    }
}

void rexRefreshScreen() {

    struct abuf ab = ABUF_INIT;

    abAppend(&ab, "\x1b[?25l", 6);
    abAppend(&ab, "\x1b[H", 3);

    rexDrawRows(&ab);

    char buf[32];
    snprintf(buf, sizeof(buf), "\x1b[%d;%dH", R.cy + 1, R.cx + 1);
    abAppend(&ab, buf, strlen(buf));

    abAppend(&ab, "\x1b[?25h", 6);

    write(STDOUT_FILENO, ab.b, ab.len);
    abFree(&ab);
}

void rexMoveCursor(char key) {
    switch(key) {
        case 'w':
            R.cy--;
            break;
        case 'a':
            R.cx--;
            break;
        case 's':
            R.cy++;
            break;
        case 'd':
            R.cx++;
            break;
    }
}

void rexProcessKeyPress() {
    char c = rexReadKey();
    switch (c) {
        case CTRL_KEY('l'):
            write(STDOUT_FILENO, "\x1b[2J", 4);
            write(STDOUT_FILENO, "\x1b[H", 3);
            exit(0);
            break;
        case 'w':
        case 'a':
        case 's':
        case 'd':
            rexMoveCursor(c);
            break;
    }
}

void initRex() {
    R.cx = 0;
    R.cy = 0;

    if (getWinSize(&R.screen_cols, &R.screen_rows) == -1) clean_up(("getWinSize Error"));   
}

int main() {
    enable_raw_mode();
    initRex();

    while (1) { 
        rexRefreshScreen();
        rexProcessKeyPress();
    }

    return 0;
}