/* What the fake headset of lhsyncd_fake.c does; set before fake_lhsyncd_run. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct fake_headset {
  int port;              /* TCP and UDP */
  int failed_forks;      /* starts of the camera reader that fail before one works */
  const char *last_line; /* the camera reader writes it and exits; NULL: the reader runs on */
};
extern struct fake_headset fake;

/* lhsyncd's main; does not return. */
void fake_lhsyncd_run(void);

#ifdef __cplusplus
}
#endif
