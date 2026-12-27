/* lhsight (Steam Frame): the camera reader lhsyncd runs in a child process (lhsight.c). */
#ifndef LHSYNC_HEADSETS_FRAME_LHSIGHT_H
#define LHSYNC_HEADSETS_FRAME_LHSIGHT_H

/* Writes lines to stdout until XRService or its buffers change; returns the exit status. Reads the cameras in the mask
 * cameras; backups[k]: the camera read instead of camera k when camera k may deliver another camera's image, -1 for none.
 * Before a given camera's frames go out it checks the CSID behind it: on the first frames, at a stream start and when a
 * watched RDI changed it reads all RDIs, sets apart those that filter one virtual channel (kernel 7.2: both upper cameras'
 * nodes deliver upper_left's image; csid_vc.h) and drops the frames found; else it reads the watched RDIs only. Registers
 * it cannot read (unless every camera given is on RDI0) or set apart: of the cameras with a backup, the first is read and
 * the others through their backups, with no more reads. Before its first F line, and when that changes, it writes
 * "U <cameras read>" ("0,2"). */
int lhsight_main(unsigned cameras, const int backups[4]);

#endif
