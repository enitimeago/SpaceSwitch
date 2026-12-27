// headsets/frame/device/csid_vc.h on CSID RDI configurations; the values read from a Steam Frame on kernel 7.2.
#include "headsets/frame/device/csid_vc.h"
#include "third_party/doctest/doctest.h"

namespace {

constexpr unsigned kRdi0 = 0x802af260;  // enabled, VC 0, RAW8, DT_ID 0
constexpr unsigned kRdi1 = 0x882af260;  // enabled, VC 0, RAW8, DT_ID 1: RDI0's VC and data type

unsigned WithVc(unsigned cfg0, unsigned vc) { return (cfg0 & ~CV_VC_MASK) | vc << CV_VC_SHIFT; }

}  // namespace

TEST_CASE("csid vc: RDI1 filtering RDI0's VC gets VC 1") {
  unsigned in[CV_NRDI] = {kRdi0, kRdi1, 0, 0}, out[CV_NRDI];
  CHECK(cv_fix(in, out) == 1u << 1);
  CHECK(out[0] == kRdi0);
  CHECK(out[1] == 0x886af260);
  CHECK(out[2] == 0);
}

TEST_CASE("csid vc: RDIs on distinct VCs or data types stay") {
  unsigned in[CV_NRDI] = {kRdi0, WithVc(kRdi1, 1), 0, 0}, out[CV_NRDI];
  CHECK(cv_fix(in, out) == 0);
  unsigned dt[CV_NRDI] = {kRdi0, (kRdi1 & ~CV_DT_MASK) | 0x2bu << 16, 0, 0};
  CHECK(cv_fix(dt, out) == 0);
  CHECK(cv_vc(out[1]) == 0);
}

TEST_CASE("csid vc: a disabled RDI is neither a duplicate nor a source") {
  unsigned in[CV_NRDI] = {kRdi0 & ~CV_EN, kRdi1, 0, 0}, out[CV_NRDI];
  CHECK(cv_fix(in, out) == 0);
  unsigned off[CV_NRDI] = {kRdi0, kRdi1 & ~CV_EN, 0, 0};
  CHECK(cv_fix(off, out) == 0);
}

TEST_CASE("csid vc: three RDIs on VC 0 get VC 1 and VC 2") {
  unsigned in[CV_NRDI] = {kRdi0, kRdi1, WithVc(kRdi1, 0), 0}, out[CV_NRDI];
  CHECK(cv_fix(in, out) == (1u << 1 | 1u << 2));
  CHECK(cv_vc(out[1]) == 1);
  CHECK(cv_vc(out[2]) == 2);
}

TEST_CASE("csid vc: watched RDIs are those a reset to VC 0 would duplicate") {
  unsigned apart[CV_NRDI] = {kRdi0, WithVc(kRdi1, 1), 0, 0};
  CHECK(cv_watch(apart) == 1u << 1);
  unsigned dup[CV_NRDI] = {kRdi0, kRdi1, 0, 0};
  CHECK(cv_watch(dup) == 0);  // nothing set apart yet
  unsigned dt[CV_NRDI] = {kRdi0, (WithVc(kRdi1, 1) & ~CV_DT_MASK) | 0x2bu << 16, 0, 0};
  CHECK(cv_watch(dt) == 0);  // another data type: a reset leaves them apart
  unsigned off[CV_NRDI] = {kRdi0 & ~CV_EN, WithVc(kRdi1, 1), 0, 0};
  CHECK(cv_watch(off) == 0);
  unsigned out[CV_NRDI];
  cv_fix(dup, out);
  CHECK(cv_watch(out) == 1u << 1);  // what cv_fix writes is watched
}

TEST_CASE("csid vc: no change onto a VC another RDI filters") {
  unsigned in[CV_NRDI] = {kRdi0, kRdi1, WithVc(kRdi1, 1), 0}, out[CV_NRDI];
  CHECK(cv_fix(in, out) == 0);
  CHECK(out[1] == kRdi1);
}

TEST_CASE("csid vc: the RDI of a video node, from its name") {
  // Upper cameras on one CSID: /dev/video6, /dev/video7. On a CSID lite each: /dev/video13, /dev/video9.
  CHECK(cv_node_rdi("msm_vfe2_video0\n") == 0);
  CHECK(cv_node_rdi("msm_vfe2_video1\n") == 1);
  CHECK(cv_node_rdi("msm_vfe4_video0\n") == 0);
  CHECK(cv_node_rdi("msm_vfe3_video0\n") == 0);
  CHECK(cv_node_rdi("msm_vfe10_video3") == 3);
}

TEST_CASE("csid vc: no RDI from any other name") {
  const char *const names[] = {"", "\n", "video0", "msm_vfe", "msm_vfe_video0", "msm_vfe2", "msm_vfe2_video",
                               "msm_vfe2_rdi0", "msm_vfe2_pix", "msm_vfe2_video4", "msm_vfe2_video00", "msm_vfe2_video10",
                               "msm_vfe2_video0x", "msm_vfe2_video-1", " msm_vfe2_video0", "MSM_VFE2_VIDEO0",
                               "msm_vfe2_video0\njunk", "msm_vfe2_video0\n\n"};
  for (const char *name : names) {
    CAPTURE(name);
    CHECK(cv_node_rdi(name) == -1);
  }
}
