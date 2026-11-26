#include "server.h"

/*
 * The list of currently connected clients. The accept loop adds to it,
 * each session thread updates and removes its own entry, and the
 * shutdown code reads it, so it is protected by clients_lock.
 * all_gone is signalled when the last client leaves, so that a server
 * shutting down can wait for every session to finish.
 */
static client_t clients[MAX_CLIENTS];
static int num_clients;
static pthread_mutex_t clients_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t all_gone = PTHREAD_COND_INITIALIZER;

/**
 * log_connected - logs the connected clients (caller holds clients_lock)
 *
 * Return: nothing
 */
static void log_connected(void)
{
	char list[MAX_CLIENTS * (ID_LEN + 2) + 1] = "";
	int i;

	for (i = 0; i < MAX_CLIENTS; i++)
	{
		if (!clients[i].used)
			continue;
		strcat(list, clients[i].student[0] ? clients[i].student : "?");
		strcat(list, " ");
	}
	log_msg("Connected clients: %d [ %s]", num_clients, list);
}

/**
 * clients_add - adds a new connection to the list
 * @fd: the client's socket
 * @addr: the client's address
 *
 * Return: the slot number, or -1 if MAX_CLIENTS are already connected
 */
int clients_add(int fd, const struct sockaddr_in *addr)
{
	int i, slot = -1;

	pthread_mutex_lock(&clients_lock);
	for (i = 0; i < MAX_CLIENTS && slot < 0; i++)
	{
		if (clients[i].used)
			continue;
		slot = i;
		clients[i].used = 1;
		clients[i].fd = fd;
		clients[i].student[0] = '\0';
		snprintf(clients[i].addr, sizeof(clients[i].addr), "%s:%d",
			 inet_ntoa(addr->sin_addr), ntohs(addr->sin_port));
		num_clients++;
		log_msg("Client connected from %s (slot %d)", clients[i].addr, i);
		log_connected();
	}
	pthread_mutex_unlock(&clients_lock);
	return (slot);
}

/**
 * clients_set_student - records who is using a connection after AUTH
 * @slot: the client's slot
 * @student: the authenticated student ID
 *
 * Return: nothing
 */
void clients_set_student(int slot, const char *student)
{
	pthread_mutex_lock(&clients_lock);
	snprintf(clients[slot].student, ID_LEN, "%s", student);
	log_connected();
	pthread_mutex_unlock(&clients_lock);
}

/**
 * clients_remove - removes a connection from the list and closes it
 * @slot: the client's slot
 *
 * Return: nothing
 */
void clients_remove(int slot)
{
	pthread_mutex_lock(&clients_lock);
	close(clients[slot].fd);
	clients[slot].used = 0;
	num_clients--;
	log_connected();
	if (num_clients == 0)
		pthread_cond_broadcast(&all_gone);
	pthread_mutex_unlock(&clients_lock);
}

/**
 * clients_stop_all - asks every session to finish (server shutdown)
 *
 * Description: shutdown(SHUT_RD) makes the session's blocked recv()
 * return 0. The session sees server_stopping(), sends "BYE SERVER_SHUTDOWN"
 * (the write side is still open) and closes the connection itself, so
 * only the session thread ever writes to its socket.
 *
 * Return: nothing
 */
void clients_stop_all(void)
{
	int i;

	pthread_mutex_lock(&clients_lock);
	for (i = 0; i < MAX_CLIENTS; i++)
		if (clients[i].used)
			shutdown(clients[i].fd, SHUT_RD);
	pthread_mutex_unlock(&clients_lock);
}

/**
 * clients_wait_empty - blocks until every client has disconnected
 *
 * Return: nothing
 */
void clients_wait_empty(void)
{
	pthread_mutex_lock(&clients_lock);
	while (num_clients > 0)
		pthread_cond_wait(&all_gone, &clients_lock);
	pthread_mutex_unlock(&clients_lock);
}
