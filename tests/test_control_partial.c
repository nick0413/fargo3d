/* Compile with -ffunction-sections -fdata-sections -Wl,--gc-sections -Ibin -Isrc. */
#include "../src/control.c"
#include <assert.h>

int main(void) {
  int pair[2], small = 4096;
  size_t received = 0, len = 1024 * 1024;
  unsigned char readbuf[16384];
  assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
  assert(setsockopt(pair[0], SOL_SOCKET, SO_SNDBUF, &small, sizeof(small)) == 0);
  fcntl(pair[0], F_SETFL, fcntl(pair[0], F_GETFL, 0) | O_NONBLOCK);
  fcntl(pair[1], F_SETFL, fcntl(pair[1], F_GETFL, 0) | O_NONBLOCK);
  ctl_client = pair[0]; ctl_buf = malloc(len); assert(ctl_buf);
  memset(ctl_buf, 0xa5, len); ctl_pending = len; ctl_offset = 0;
  ctl_flush();
  assert(ctl_client >= 0 && ctl_pending == len && ctl_offset > 0 && ctl_offset < len);
  while (received < len) {
    ssize_t n = recv(pair[1], readbuf, sizeof(readbuf), 0);
    if (n > 0) {
      for (ssize_t i = 0; i < n; i++) assert(readbuf[i] == 0xa5);
      received += (size_t)n;
    }
    ctl_flush();
  }
  assert(ctl_pending == 0 && ctl_seq == 1 && ctl_dropped == 0);
  ctl_close_client(); close(pair[1]); free(ctl_buf);
  puts("PASS: partial nonblocking writes retain the connection and complete the frame");
  return 0;
}
