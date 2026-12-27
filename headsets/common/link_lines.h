/* Lines lhsyncd sends on the link (link protocol version 1). */
#ifndef LHSYNC_HEADSETS_COMMON_LINK_LINES_H
#define LHSYNC_HEADSETS_COMMON_LINK_LINES_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LL_TCP_PORT 47280
#define LL_UDP_PORT 47281

struct ll_identity {
  const char *serial;   /* no space */
  const char *model;    /* no space */
  const char *fw;       /* no space; may be empty */
  const char *module;   /* the module= value */
  const char *part;     /* the part= value */
  const char *codename; /* the codename= value; empty or NULL: no codename field */
  int update;           /* 1: the part updates itself on "R update"; the hello says update=1 */
};

/* Replaces every space and tab of s with '_'. */
void ll_underscores(char *s);

/* "QLHS 1 <serial> <tcp port> <model> <idle|capturing> part=<part> peers=<peers>" */
int ll_discovery_reply(char *b, size_t n, const struct ll_identity *id, int tcp_port, int capturing, const char *peers);

/* 1 when the datagram d (len bytes) is a discovery query: it starts with "QLHS?". */
int ll_is_discovery_query(const char *d, size_t len);

/* "H QuestLHSync 1 serial=<serial> model=<model> fw=<fw> module=<module> part=<part>[ codename=<codename>][ update=1]\n"
 * A field " input=<0|1>" follows when input >= 0, a field " nonce=<nonce>" when nonce is not NULL or empty. */
int ll_hello(char *b, size_t n, const struct ll_identity *id, int input, const char *nonce);

/* "C <len> <name>\n", followed on the link by len bytes of calibration payload. */
int ll_calibration(char *b, size_t n, size_t len, const char *name);

/* "<kind> <text>\n" for kind 'I', 'W' or 'E'. */
int ll_message(char *b, size_t n, char kind, const char *text);

/* "E <capture name>: <first 250 bytes of text>\n": a line of the camera reader that is not one of its records. */
int ll_stray(char *b, size_t n, const char *capture_name, const char *text, size_t len);

/* 1 when the reader line ln (len bytes, '\n' included) is one of its records: "F ", "T ", "I ", "W " or "E ". */
int ll_is_record(const char *ln, size_t len);

/* Parses the reader line "U <cameras>" (ln, len bytes, '\n' included): camera numbers separated by commas ("0,2"), to
 * out (n bytes). Returns 1 on success. lhsyncd keeps it; it does not go on the link. */
int ll_parse_use(const char *ln, size_t len, char *out, size_t n);

/* Parses "P <seq> <pc_ns>". Returns 1 on success. */
int ll_parse_ping(const char *line, unsigned *seq, long long *pc_ns);

/* "Q <seq> <pc_ns> <mono_ns>\n" */
int ll_pong(char *b, size_t n, unsigned seq, long long pc_ns, long long mono_ns);

/* 1 when the client line (without '\n') is "R update": the PC asks the part to update itself. */
int ll_is_update_request(const char *line);

#ifdef __cplusplus
}
#endif

#endif
