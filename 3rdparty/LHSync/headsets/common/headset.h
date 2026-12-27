/* Device interface of a headset part: lhsyncd.c calls these functions; each headset's backend implements them. */
#ifndef LHSYNC_HEADSETS_COMMON_HEADSET_H
#define LHSYNC_HEADSETS_COMMON_HEADSET_H

#include <stddef.h>
#include <sys/types.h>

/* Version of the headset part, from the repository's VERSION file. */
#ifndef LHSYNC_PART_VERSION
#define LHSYNC_PART_VERSION "dev"
#endif

/* Label of stray output of the camera reader: "E <hs_capture_name>: <text>". */
extern const char *const hs_capture_name;

/* Writes one line to the headset's log. */
void hs_log(const char *line);

/* Runs once after lhsyncd has bound its ports; argc and argv are lhsyncd's. */
void hs_init(int argc, char **argv);

/* Serial, model and firmware, n bytes each. */
void hs_device_info(char *serial, char *model, char *fw, size_t n);

/* Camera calibration for a client: *data is malloc'd (the caller frees it), name is the name of the "C" line. use: the
 * cameras the camera reader reads, from its last "U" line ("0,2"), or NULL before one. */
int hs_calibration(char **data, size_t *len, char *name, size_t n, const char *use);

/* Starts the camera reader with stdout and stderr on out_fd (the caller closes its copy). */
pid_t hs_capture_start(int out_fd, char *msg, size_t n);

/* State of the parts the camera reader needs: < 0 a fault (msg "<code> <text>"), > 0 a repair was made (msg says which;
 * called once more), 0 ready (msg empty, or a note for the clients). */
int hs_self_check(char *msg, size_t n);

/* Path of the part's update script, run on "R update"; NULL: none. */
const char *hs_updater(void);

/* Path of the relay key file (relay_lines.h); NULL: the headset takes no controller relay. */
const char *hs_relay_key(void);

/* One relay line of the paired PC (len bytes, ending in a line feed), its code removed, for the headset's runtime. */
void hs_relay_line(const char *line, size_t len);

/* The relay lines ended: the PC left, or its lines are refused. */
void hs_relay_end(void);

#endif
