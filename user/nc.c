// nc - netcat thu nho cho UDP.
//   nc -u <a.b.c.d> <port>   client: gui moi dong stdin toi ip:port
//   nc -u -l <port>          listen: bind port, tra loi cho peer gui datagram dau tien
//
// Minh hoa "socket la file descriptor": sau fork, tien trinh con dung chinh
// socket ke thua de recvfrom va in ra stdout; tien trinh cha doc stdin va sendto.
// Che do listen: cha chi biet peer khi con nhan datagram dau tien -> con bao
// (ip, port) cho cha qua pipe (bien khong chia se duoc giua 2 tien trinh).
// stdin het (EOF / Ctrl-D): kill con, wait, close socket, exit 0.
// Thong bao/loi ra stderr de stdout chi chua du lieu nhan duoc.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define BUFSZ 1472   // payload UDP toi da

static char rbuf[BUFSZ], lbuf[BUFSZ];

static void
usage(void)
{
  fprintf(2, "usage: nc -u a.b.c.d port\n       nc -u -l port\n");
  exit(1);
}

// "1".."65535", chi gom chu so; -1 neu sai.
static int
parseport(const char *s)
{
  int v = 0;

  if (*s == 0)
    return -1;
  for (; *s; s++) {
    if (*s < '0' || *s > '9')
      return -1;
    v = v * 10 + (*s - '0');
    if (v > 65535)
      return -1;
  }
  return v >= 1 ? v : -1;
}

// Tien trinh con: nhan datagram, in ra stdout. Neu report >= 0 (listen),
// gui (ip, port) cua datagram dau tien cho cha qua pipe roi dong pipe.
static void
receiver(int fd, int report)
{
  uint32 ip;
  int port, n;

  for (;;) {
    n = recvfrom(fd, rbuf, sizeof(rbuf), &ip, &port);
    if (n < 0)
      exit(1);
    if (report >= 0) {
      if (write(report, &ip, sizeof(ip)) != sizeof(ip) ||
          write(report, &port, sizeof(port)) != sizeof(port))
        exit(1);
      close(report);
      report = -1;
    }
    if (n > 0 && write(1, rbuf, n) != n)
      exit(1);
  }
}

// Doc 1 dong tu stdin (gom ca '\n') vao lbuf. Tra ve so byte, 0 neu EOF.
// Dong dai hon BUFSZ bi cat thanh nhieu datagram.
static int
readline(void)
{
  int n = 0;
  char c;

  while (n < BUFSZ) {
    if (read(0, &c, 1) != 1)
      break;
    lbuf[n++] = c;
    if (c == '\n')
      break;
  }
  return n;
}

int
main(int argc, char *argv[])
{
  int listen = 0, fd, pid, n, rc = 0, pfd[2] = { -1, -1 };
  int port, peerport = 0, havepeer = 0;
  uint peer = 0;

  if (argc == 4 && strcmp(argv[1], "-u") == 0 && strcmp(argv[2], "-l") == 0) {
    listen = 1;
    if ((port = parseport(argv[3])) < 0)
      usage();
  } else if (argc == 4 && strcmp(argv[1], "-u") == 0) {
    if (parseip(argv[2], &peer) < 0 || peer == 0 || (peerport = parseport(argv[3])) < 0)
      usage();
    havepeer = 1;
  } else {
    usage();
  }

  if ((fd = socket()) < 0) {
    fprintf(2, "nc: socket failed\n");
    exit(1);
  }
  if (listen) {
    if (bind(fd, port) < 0) {
      fprintf(2, "nc: bind %d failed\n", port);
      close(fd);
      exit(1);
    }
    if (pipe(pfd) < 0) {
      fprintf(2, "nc: pipe failed\n");
      close(fd);
      exit(1);
    }
    fprintf(2, "nc: listening on udp port %d\n", port);
  }

  if ((pid = fork()) < 0) {
    fprintf(2, "nc: fork failed\n");
    exit(1);
  }
  if (pid == 0) {
    if (listen)
      close(pfd[0]);
    receiver(fd, listen ? pfd[1] : -1);
  }
  if (listen)
    close(pfd[1]);

  while ((n = readline()) > 0) {
    if (!havepeer) {
      // Chua ai gui toi: cho con bao dia chi peer qua pipe.
      if (read(pfd[0], &peer, sizeof(peer)) != sizeof(peer) ||
          read(pfd[0], &peerport, sizeof(peerport)) != sizeof(peerport)) {
        fprintf(2, "nc: no peer\n");
        rc = 1;
        break;
      }
      havepeer = 1;
      close(pfd[0]);
      pfd[0] = -1;
    }
    if (sendto(fd, lbuf, n, peer, peerport) != n) {
      fprintf(2, "nc: sendto failed\n");
      rc = 1;
      break;
    }
  }

  kill(pid);
  wait(0);
  if (pfd[0] >= 0)
    close(pfd[0]);
  close(fd);
  exit(rc);
}
