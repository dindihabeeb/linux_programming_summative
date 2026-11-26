#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

/*
 * The protocol (text, one message per line, lines end with '\n').
 *
 *   server -> client on connect:   HELLO <welcome text>
 *
 *   client -> server               server -> client
 *   AUTH <student_id>              OK AUTH <student name>
 *                                  ERR AUTH_FAILED <attempts left>
 *                                  ERR TOO_MANY_ATTEMPTS   (then closes)
 *   LIST                           EVENT <id>|<name>|<capacity>|<registered>
 *                                  ... one line per event, then: END
 *   REGISTER <event_id>            OK REGISTERED <event_id> <places left>
 *                                  ERR FULL <event_id>
 *                                  ERR DUPLICATE <event_id>
 *                                  ERR NO_SUCH_EVENT <event_id>
 *   MY                             MINE <event_id>|<name> ... then: END
 *   QUIT                           BYE
 *
 *   Any command except AUTH/QUIT before a successful AUTH:
 *                                  ERR NOT_AUTHENTICATED
 *   Unknown command:               ERR BAD_COMMAND
 *   Idle for too long:             ERR TIMEOUT          (then closes)
 *   Server stopping (Ctrl-C):      BYE SERVER_SHUTDOWN  (then closes)
 *   Too many clients connected:    ERR SERVER_FULL      (then closes)
 */

#define DEFAULT_PORT	9090
#define LINE_LEN	256	/* longest protocol line */
#define ID_LEN		16	/* longest student ID, with the '\0' */

/**
 * struct conn_s - A socket with a receive buffer, to read line by line
 *
 * @fd: The connected socket
 * @buf: Bytes received but not yet returned as a line
 * @len: Number of bytes in @buf
 *
 * Description: TCP is a byte stream, not a message stream. One recv()
 * can return half a line or several lines, so the bytes are kept here
 * until a complete line (ending in '\n') is available.
 */
typedef struct conn_s
{
	int	fd;
	char	buf[1024];
	size_t	len;
} conn_t;

/* common.c */
void conn_init(conn_t *c, int fd);
int recv_line(conn_t *c, char *line, size_t size);
int send_line(int fd, const char *fmt, ...);

#endif /* COMMON_H */
