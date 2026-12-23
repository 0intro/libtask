/* testnet: check that each of two tasks that wait in netaccept on one
 * port gets a connection. It is silent and exits 0 when each does.
 */
#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <task.h>

enum {
	STACK = 32768,
	TIMEOUT = 30	/* seconds before a hang fails the test */
};

static int failed;
static int lfd;
static int naccept;

static void
fail(char *what, int n)
{
	fprintf(stderr, "testnet: %s %d\n", what, n);
	failed = 1;
}

static void
timeout(int sig)
{
	static char msg[] = "testnet: timed out\n";

	(void)sig;
	write(2, msg, sizeof msg - 1);
	_exit(1);
}

static void
accepttask(void *v)
{
	int fd;

	(void)v;
	if((fd = netaccept(lfd, 0, 0)) < 0)
		fail("netaccept gave", fd);
	else
		close(fd);
	naccept++;
}

/* Both tasks wait when the first connection comes, and one gets it. */
static void
checkaccept(void)
{
	struct sockaddr_in sa;
	socklen_t len;
	int i, fd;

	len = sizeof sa;
	if((lfd = netannounce(TCP, "127.0.0.1", 0)) < 0 || getsockname(lfd, (void*)&sa, &len) < 0){
		perror("testnet: netannounce");
		taskexitall(1);
	}
	taskcreate(accepttask, 0, STACK);
	taskcreate(accepttask, 0, STACK);
	taskdelay(5);
	for(i=0; i<2; i++){
		if((fd = netdial(TCP, "127.0.0.1", ntohs(sa.sin_port))) < 0)
			fail("netdial gave", fd);
		else
			close(fd);
		taskdelay(20);
	}
	while(naccept < 2)
		taskdelay(1);
	close(lfd);
}

void
taskmain(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	signal(SIGALRM, timeout);
	alarm(TIMEOUT);
	checkaccept();
	taskexitall(failed);
}
