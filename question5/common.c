#include "common.h"

/**
 * conn_init - prepares a line reader for a connected socket
 * @c: the reader
 * @fd: the socket
 *
 * Return: nothing
 */
void conn_init(conn_t *c, int fd)
{
	c->fd = fd;
	c->len = 0;
}

/**
 * take_line - removes the first complete line from the buffer, if any
 * @c: the reader
 * @line: where to copy the line, without "\r\n" or "\n"
 * @size: size of @line
 *
 * Return: 1 if a line was taken, 0 if no complete line is buffered
 */
static int take_line(conn_t *c, char *line, size_t size)
{
	char *nl = memchr(c->buf, '\n', c->len);
	size_t n, used;

	if (!nl)
		return (0);
	used = nl - c->buf + 1;
	n = nl - c->buf;
	if (n > 0 && c->buf[n - 1] == '\r')	/* accept CRLF too */
		n--;
	if (n >= size)
		n = size - 1;
	memcpy(line, c->buf, n);
	line[n] = '\0';
	memmove(c->buf, c->buf + used, c->len - used);
	c->len -= used;
	return (1);
}

/**
 * recv_line - receives one line from the socket
 * @c: the reader
 * @line: where to store the line (without the newline)
 * @size: size of @line
 *
 * Description: calls recv() until a '\n' arrives. A line longer than the
 * buffer is an error (a client cannot make the server buffer forever).
 *
 * Return: 1 if a line was read, 0 if the peer closed the connection
 * (end of stream), -1 on error with errno set (EAGAIN/EWOULDBLOCK when
 * the receive timeout expired, ECONNRESET when the peer vanished,
 * EMSGSIZE for a line that is too long)
 */
int recv_line(conn_t *c, char *line, size_t size)
{
	ssize_t n;

	while (!take_line(c, line, size))
	{
		if (c->len == sizeof(c->buf))
		{
			errno = EMSGSIZE;
			return (-1);
		}
		n = recv(c->fd, c->buf + c->len, sizeof(c->buf) - c->len, 0);
		if (n == 0)
			return (0);
		if (n < 0)
		{
			if (errno == EINTR)
				continue;
			return (-1);
		}
		c->len += (size_t)n;
	}
	return (1);
}

/**
 * send_line - formats a line, adds '\n' and sends all of it
 * @fd: the socket
 * @fmt: printf-style format
 *
 * Description: send() may send only part of the data, so it is called
 * until every byte is gone. MSG_NOSIGNAL: if the peer has disconnected,
 * send() returns EPIPE instead of killing the process with SIGPIPE.
 *
 * Return: 0 on success, -1 on error
 */
int send_line(int fd, const char *fmt, ...)
{
	char buf[LINE_LEN * 2];
	va_list ap;
	int len;
	size_t sent = 0;
	ssize_t n;

	va_start(ap, fmt);
	len = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
	va_end(ap);
	if (len < 0)
		return (-1);
	if ((size_t)len > sizeof(buf) - 2)
		len = sizeof(buf) - 2;
	buf[len++] = '\n';
	while (sent < (size_t)len)
	{
		n = send(fd, buf + sent, len - sent, MSG_NOSIGNAL);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return (-1);
		sent += (size_t)n;
	}
	return (0);
}
