/* Lines lhsyncd sends on the link. */
#include "link_lines.h"

#include <stdio.h>
#include <string.h>

static int fits(int k, size_t n) { return k >= 0 && (size_t)k < n ? k : -1; }

void ll_underscores(char *s) {
  for (; *s; s++)
    if (*s == ' ' || *s == '\t') *s = '_';
}

int ll_discovery_reply(char *b, size_t n, const struct ll_identity *id, int tcp_port, int capturing, const char *peers) {
  return fits(snprintf(b, n, "QLHS 1 %s %d %s %s part=%s peers=%s", id->serial, tcp_port, id->model,
                       capturing ? "capturing" : "idle", id->part, peers && peers[0] ? peers : "-"),
              n);
}

int ll_is_discovery_query(const char *d, size_t len) { return len >= 5 && !memcmp(d, "QLHS?", 5); }

int ll_hello(char *b, size_t n, const struct ll_identity *id, int input, const char *nonce) {
  int k = snprintf(b, n, "H QuestLHSync 1 serial=%s model=%s fw=%s module=%s part=%s", id->serial, id->model, id->fw,
                   id->module, id->part);
  if (fits(k, n) < 0) return -1;
  if (id->codename && id->codename[0]) {
    int m = snprintf(b + k, n - (size_t)k, " codename=%s", id->codename);
    if (fits(m, n - (size_t)k) < 0) return -1;
    k += m;
  }
  if (id->update) {
    int m = snprintf(b + k, n - (size_t)k, " update=1");
    if (fits(m, n - (size_t)k) < 0) return -1;
    k += m;
  }
  if (input >= 0) {
    int m = snprintf(b + k, n - (size_t)k, " input=%d", input ? 1 : 0);
    if (fits(m, n - (size_t)k) < 0) return -1;
    k += m;
  }
  if (nonce && nonce[0]) {
    int m = snprintf(b + k, n - (size_t)k, " nonce=%s", nonce);
    if (fits(m, n - (size_t)k) < 0) return -1;
    k += m;
  }
  if ((size_t)k + 1 >= n) return -1;
  b[k++] = '\n';
  b[k] = 0;
  return k;
}

int ll_calibration(char *b, size_t n, size_t len, const char *name) {
  return fits(snprintf(b, n, "C %llu %s\n", (unsigned long long)len, name), n);
}

int ll_message(char *b, size_t n, char kind, const char *text) { return fits(snprintf(b, n, "%c %s\n", kind, text), n); }

int ll_stray(char *b, size_t n, const char *capture_name, const char *text, size_t len) {
  int shown = (int)(len > 250 ? 250 : len);
  return fits(snprintf(b, n, "E %s: %.*s\n", capture_name, shown, text), n);
}

int ll_is_record(const char *ln, size_t len) { return len >= 2 && ln[0] && strchr("FTIWE", ln[0]) && ln[1] == ' '; }

int ll_parse_use(const char *ln, size_t len, char *out, size_t n) {
  if (len && ln[len - 1] == '\n') len--;
  if (len < 3 || ln[0] != 'U' || ln[1] != ' ' || len - 2 >= n) return 0;
  const char *s = ln + 2;
  size_t m = len - 2;
  for (size_t i = 0; i < m; i++) {
    int digit = s[i] >= '0' && s[i] <= '9';
    if (!digit && (s[i] != ',' || i == 0 || i + 1 == m || s[i - 1] == ',')) return 0;
  }
  memcpy(out, s, m);
  out[m] = 0;
  return 1;
}

int ll_parse_ping(const char *line, unsigned *seq, long long *pc_ns) {
  return sscanf(line, "P %u %lld", seq, pc_ns) == 2;
}

int ll_pong(char *b, size_t n, unsigned seq, long long pc_ns, long long mono_ns) {
  return fits(snprintf(b, n, "Q %u %lld %lld\n", seq, pc_ns, mono_ns), n);
}

int ll_is_update_request(const char *line) { return !strcmp(line, "R update") || !strcmp(line, "R update\r"); }
