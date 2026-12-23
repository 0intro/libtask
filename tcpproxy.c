#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <task.h>
#include <stdlib.h>
#include <sys/socket.h>

enum
{
	STACK = 32768
};

static int verbose;

/* A connection that two tasks copy, one in each direction. */
typedef struct Conn Conn;
struct Conn
{
	int	fd;
	int	remotefd;
	int	ntask;	/* tasks that still use the descriptors */
};

char *server;
int port;
void proxytask(void*);
void sendtask(void*);
void recvtask(void*);

void
taskmain(int argc, char **argv)
{
	int cfd, fd;
	int rport;
	char remote[46];

	if(argc != 4){
		fprintf(stderr, "usage: tcpproxy localport server remoteport\n");
		taskexitall(1);
	}
	server = argv[2];
	port = atoi(argv[3]);
	signal(SIGPIPE, SIG_IGN);

	if((fd = netannounce(TCP, 0, atoi(argv[1]))) < 0){
		fprintf(stderr, "cannot announce on tcp port %d: %s\n", atoi(argv[1]), strerror(errno));
		taskexitall(1);
	}
	if(fdnoblock(fd) < 0){
		fprintf(stderr, "fdnoblock\n");
		taskexitall(1);
	}
	for(;;){
		if((cfd = netaccept(fd, remote, &rport)) < 0){
			/* out of descriptors, say, until connections close */
			taskdelay(100);
			continue;
		}
		if(verbose)
			fprintf(stderr, "connection from %s:%d\n", remote, rport);
		taskcreate(proxytask, (void*)(uintptr_t)cfd, STACK);
	}
}

void
proxytask(void *v)
{
	int fd, remotefd;
	Conn *c;

	fd = (int)(uintptr_t)v;
	if((remotefd = netdial(TCP, server, port)) < 0){
		close(fd);
		return;
	}

	if(verbose)
		fprintf(stderr, "connected to %s:%d\n", server, port);

	c = malloc(sizeof *c);
	if(c == 0){
		fprintf(stderr, "out of memory\n");
		abort();
	}
	c->fd = fd;
	c->remotefd = remotefd;
	c->ntask = 2;
	taskcreate(sendtask, c, STACK);
	taskcreate(recvtask, c, STACK);
}

static void
copy(Conn *c, int rfd, int wfd)
{
	int n;
	char buf[2048];

	while((n = fdread(rfd, buf, sizeof buf)) > 0)
		if(fdwrite(wfd, buf, n) != n)
			break;
	shutdown(wfd, SHUT_WR);
	if(--c->ntask > 0)
		return;
	close(c->fd);
	close(c->remotefd);
	free(c);
}

void
sendtask(void *v)
{
	Conn *c;

	c = v;
	copy(c, c->fd, c->remotefd);
}

void
recvtask(void *v)
{
	Conn *c;

	c = v;
	copy(c, c->remotefd, c->fd);
}

