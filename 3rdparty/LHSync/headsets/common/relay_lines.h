/* Controller relay lines of the link: the relay key, the number of a connection and the code of a line. */
#ifndef LHSYNC_HEADSETS_COMMON_RELAY_LINES_H
#define LHSYNC_HEADSETS_COMMON_RELAY_LINES_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RL_KEY_BYTES 32
#define RL_NONCE_BYTES 16
#define RL_CODE_DIGITS 16

/* SHA-256 of data. */
void rl_sha256(const void *data, size_t len, unsigned char out[32]);

/* HMAC-SHA-256 of the n parts, one after another, under key. */
void rl_hmac(const unsigned char *key, size_t key_len, const void *const *parts, const size_t *lens, int n,
             unsigned char out[32]);

/* Writes 2 * n lower-case hex digits and a NUL to out. */
void rl_hex(const unsigned char *in, size_t n, char *out);

/* Reads the 2 * n hex digits text (text_len bytes) into out. Returns 1 when text is exactly those digits. */
int rl_unhex(const char *text, size_t text_len, unsigned char *out, size_t n);

/* The code of a relay line's text: RL_CODE_DIGITS hex digits and a NUL to out. counter: relay lines checked on the
 * connection before this one. */
void rl_code(const unsigned char key[RL_KEY_BYTES], const unsigned char nonce[RL_NONCE_BYTES],
             unsigned long long counter, const char *text, size_t len, char out[RL_CODE_DIGITS + 1]);

/* The length of text when line (len bytes, no '\n') is "<text> <code>" with the rl_code of text, else -1. */
int rl_check(const unsigned char key[RL_KEY_BYTES], const unsigned char nonce[RL_NONCE_BYTES],
             unsigned long long counter, const char *line, size_t len);

/* Relay state of one connection. */
struct rl_session {
  unsigned char nonce[2][RL_NONCE_BYTES]; /* the connection's nonces: the newest, the one before it */
  unsigned long long n[2];                /* relay lines with a matching code under each nonce */
  int nonces;                             /* nonces the connection has: 0, 1 or 2 */
  int proven;                             /* 1: a "K" line of the connection matched */
};

#define RL_DROPPED (-1) /* the code matches under neither nonce: the line is not taken */
#define RL_REFUSED (-2) /* the same for a "K" line: the answer is "K 0" */
#define RL_PROVEN (-3)  /* the first matching "K" line: the answer is "K 1" */
#define RL_NOTHING (-4) /* a matching line that is not passed on: "K" again, or a line before the first "K" */

/* A connection without a nonce. */
void rl_session_reset(struct rl_session *s);

/* Makes nonce the connection's newest; the newest before it stays valid, the one before that ends. */
void rl_session_nonce(struct rl_session *s, const unsigned char nonce[RL_NONCE_BYTES]);

/* Checks one relay line of the connection (len bytes, no '\n') under its nonces; the counter of a nonce is the count
 * of matching lines under it. Returns the length of the line's text when the line is passed on (a line other than
 * "K" after a matching "K"), else an RL_ value. */
int rl_session_line(struct rl_session *s, const unsigned char key[RL_KEY_BYTES], const char *line, size_t len);

/* Reads a relay key file: 2 * RL_KEY_BYTES hex digits, then white space or the end. Returns 1 with key filled. */
int rl_read_key(const char *path, unsigned char key[RL_KEY_BYTES]);

/* n bytes of /dev/urandom to out. Returns 1 on success. */
int rl_random(unsigned char *out, size_t n);

/* 1 when the client line (without '\n') is a relay line: "K", "M", "X" or "D", then a space. */
int rl_is_relay_line(const char *line);

#ifdef __cplusplus
}
#endif

#endif
