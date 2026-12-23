LIB=libtask.a
TCPLIBS=
LIBS=
# glibc before 2.17
#LIBS=-lrt

ASM=asm.o
OFILES=\
	$(ASM)\
	channel.o\
	context.o\
	fd.o\
	net.o\
	print.o\
	qlock.o\
	rendez.o\
	task.o\
	ip.o\

TESTS=testfdwait testclock testnet

all: $(LIB) echo httpload primes tcpload tcpproxy testdelay

$(OFILES): taskimpl.h task.h 386-ucontext.h power-ucontext.h ip.h

AS=gcc -c
CC=gcc
CFLAGS=-Wall -Wextra -c -I. -ggdb
#CFLAGS+=-DUSE_VALGRIND -I/usr/include/valgrind

%.o: %.S
	$(AS) $*.S

%.o: %.c
	$(CC) $(CFLAGS) $*.c

$(LIB): $(OFILES)
	ar rvc $(LIB) $(OFILES)

echo: echo.o $(LIB)
	$(CC) -o echo echo.o $(LIB) $(LIBS)

primes: primes.o $(LIB)
	$(CC) -o primes primes.o $(LIB) $(LIBS)

tcpload: tcpload.o $(LIB)
	$(CC) -o tcpload tcpload.o $(LIB) $(LIBS)

tcpproxy: tcpproxy.o $(LIB)
	$(CC) -o tcpproxy tcpproxy.o $(LIB) $(TCPLIBS) $(LIBS)

httpload: httpload.o $(LIB)
	$(CC) -o httpload httpload.o $(LIB) $(LIBS)

testdelay: testdelay.o $(LIB)
	$(CC) -o testdelay testdelay.o $(LIB) $(LIBS)

testdelay1: testdelay1.o $(LIB)
	$(CC) -o testdelay1 testdelay1.o $(LIB) $(LIBS)

testfdwait: testfdwait.o $(LIB)
	$(CC) -o testfdwait testfdwait.o $(LIB) $(LIBS)

testclock: testclock.o $(LIB)
	$(CC) -o testclock testclock.o $(LIB) $(LIBS)

testnet: testnet.o $(LIB)
	$(CC) -o testnet testnet.o $(LIB) $(TCPLIBS) $(LIBS)

check: $(TESTS)
	for i in $(TESTS); do ./$$i || exit 1; done

clean:
	rm -f *.o echo primes tcpload tcpproxy httpload testdelay testdelay1 $(TESTS) $(LIB)

install: $(LIB)
	cp $(LIB) /usr/local/lib
	cp task.h /usr/local/include

