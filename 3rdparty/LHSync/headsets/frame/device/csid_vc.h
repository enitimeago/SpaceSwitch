/* CSID virtual-channel filters (Steam Frame, Valve's camss kernel). Kernel 6.18 set RDI n to VC n; kernel 7.2 sets every
 * RDI to VC 0 ("media: qcom: camss: Fix RDI streaming for CSID GEN3"). The upper cameras reach the video nodes in two ways:
 * - One CSI-2 link: upper_left on VC 0, upper_right on VC 1, one CSID taking it, its RDI0 and RDI1 feeding the two video
 *   nodes. On 7.2 both nodes deliver upper_left's image. cv_fix finds the RDIs that filter what a lower RDI filters and
 *   sets each to the VC of its number, as 6.18 did.
 * - A link each, to RDI0 of a CSID lite each. RDI0 filters VC 0 on both kernels: nothing to set apart. The kernel gives no
 *   access to the registers of a CSID lite (EINVAL). */
#ifndef LHSYNC_HEADSETS_FRAME_CSID_VC_H
#define LHSYNC_HEADSETS_FRAME_CSID_VC_H

#define CV_NRDI 4
#define CV_CFG0(n) (0x500u + 0x100u * (unsigned)(n)) /* CSID_RDI_CFG0(n), offset from the CSID's base */
#define CV_EN (1u << 31)
#define CV_VC_SHIFT 22
#define CV_VC_MASK (0x1fu << CV_VC_SHIFT)
#define CV_DT_MASK (0x3fu << 16)

static inline unsigned cv_vc(unsigned cfg0) { return (cfg0 & CV_VC_MASK) >> CV_VC_SHIFT; }

/* 1 when RDI n of cfg0 is enabled and filters VC vc and the data type of dt_of. */
static inline int cv_takes(const unsigned cfg0[CV_NRDI], int n, unsigned vc, unsigned dt_of) {
  return (cfg0[n] & CV_EN) && cv_vc(cfg0[n]) == vc && (cfg0[n] & CV_DT_MASK) == (dt_of & CV_DT_MASK);
}

/* cfg0: RDI0-3 CFG0 of one CSID. An enabled RDI n that filters the VC and data type of an enabled lower RDI gets VC n,
 * unless another enabled RDI filters VC n and that data type already. fixed: cfg0 with those changes. Returns the RDIs
 * changed, a bit each. */
static inline unsigned cv_fix(const unsigned cfg0[CV_NRDI], unsigned fixed[CV_NRDI]) {
  unsigned changed = 0;
  for (int n = 0; n < CV_NRDI; n++) fixed[n] = cfg0[n];
  for (int n = 1; n < CV_NRDI; n++) {
    if (!(fixed[n] & CV_EN) || cv_vc(fixed[n]) == (unsigned)n) continue;
    int dup = 0, taken = 0;
    for (int j = 0; j < n; j++) dup |= cv_takes(fixed, j, cv_vc(fixed[n]), fixed[n]);
    for (int j = 0; j < CV_NRDI; j++) taken |= j != n && cv_takes(fixed, j, (unsigned)n, fixed[n]);
    if (!dup || taken) continue;
    fixed[n] = (fixed[n] & ~CV_VC_MASK) | (unsigned)n << CV_VC_SHIFT;
    changed |= 1u << n;
  }
  return changed;
}

/* The RDIs that a reset to VC 0 (the kernel's, at a stream start) would make filter what a lower RDI filters: enabled,
 * on a VC other than 0, with a lower enabled RDI on VC 0 and their data type. A bit each; their values are watched. */
static inline unsigned cv_watch(const unsigned cfg0[CV_NRDI]) {
  unsigned m = 0;
  for (int n = 1; n < CV_NRDI; n++) {
    if (!(cfg0[n] & CV_EN) || cv_vc(cfg0[n]) == 0) continue;
    for (int j = 0; j < n; j++)
      if (cv_takes(cfg0, j, 0, cfg0[n])) {
        m |= 1u << n;
        break;
      }
  }
  return m;
}

/* The CSID RDI that feeds a video node, from the node's name (/sys/class/video4linux/<node>/name): RDI n feeds
 * "msm_vfe<vfe>_video<n>" (camss links the source pad of RDI n to line n of the VFE; line 3 can be the VFE's PIX line).
 * -1 for any other name. */
static inline int cv_node_rdi(const char *name) {
  const char *s = name;
  for (const char *p = "msm_vfe"; *p; p++, s++)
    if (*s != *p) return -1;
  if (*s < '0' || *s > '9') return -1;
  while (*s >= '0' && *s <= '9') s++;
  for (const char *p = "_video"; *p; p++, s++)
    if (*s != *p) return -1;
  if (*s < '0' || *s >= '0' + CV_NRDI) return -1;
  int n = *s++ - '0';
  return *s == 0 || (*s == '\n' && s[1] == 0) ? n : -1;
}

#endif
