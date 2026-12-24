/* testnet: check that each of two tasks that wait in netaccept on one
 * port gets a connection, and that netlookup takes a numeric address of
 * either family, and returns -1 for a name that it cannot find, also
 * after one that it can. It is silent and exits 0 when every check
 * passes.
 */
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <task.h>

enum {
	STACK = 32768,
	LABEL = 100,	/* DNS allows 63 bytes between dots */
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

static void
checklookup(void)
{
	static unsigned char v4[16] = {
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 127, 0, 0, 1
	};
	unsigned char ip[16];
	char name[LABEL+1];
	int n;

	memset(name, 'x', LABEL);
	name[LABEL] = '\0';
	if((n = netlookup("127.0.0.1", ip)) != 0 || memcmp(ip, v4, sizeof ip) != 0)
		fail("netlookup of 127.0.0.1 gave", n);
	if((n = netlookup("::1", ip)) != 0 || memcmp(ip, &in6addr_loopback, sizeof ip) != 0)
		fail("netlookup of ::1 gave", n);
	if((n = netlookup("localhost", ip)) != 0)
		fail("netlookup of localhost gave", n);
	if((n = netlookup(name, ip)) != -1)
		fail("netlookup of a name that is too long gave", n);
}

void
taskmain(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	signal(SIGALRM, timeout);
	alarm(TIMEOUT);
	checkaccept();
	checklookup();
	taskexitall(failed);
}
