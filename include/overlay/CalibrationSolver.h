// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md
//
// SpaceSync's calibration solver, moved out of Calibration.cpp so it builds and is tested without OpenVR,
// ImGui or the calibration context. Depends on Eigen only.

#pragma once

#include <Core>
#include <string>
#include <vector>

struct Pose
{
	Eigen::Matrix3d rot;
	Eigen::Vector3d trans;

	Pose() { }
	// Any 3x4 row-major matrix with an `m[3][4]` member, such as vr::HmdMatrix34_t.
	template<class Matrix34>
	Pose(const Matrix34 &hmdMatrix)
	{
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				rot(i,j) = hmdMatrix.m[i][j];
			}
		}
		trans = Eigen::Vector3d(hmdMatrix.m[0][3], hmdMatrix.m[1][3], hmdMatrix.m[2][3]);
	}
	Pose(double x, double y, double z) : trans(Eigen::Vector3d(x,y,z)) { }
};

struct Sample
{
	Pose ref, target;
	bool valid;
	double time = 0.0;
	Sample() : valid(false) { }
	Sample(Pose ref, Pose target) : valid(true), ref(ref), target(target) { }
};

struct DSample
{
	bool valid;
	Eigen::Vector3d ref, target;
};

// Receives the solver's progress and diagnostic lines. Calibration.cpp points it at CalCtx.Log.
extern void (*SolverLog)(const std::string &msg);

extern const double AxisVarianceThreshold;
// Fitted headset scales outside this range are rejected.
extern const double MinCalibratedScale, MaxCalibratedScale;

Eigen::Vector3d RotationVector(const Eigen::Matrix3d& rot);
double AngleFromRotationMatrix3(const Eigen::Matrix3d& rot);

DSample DeltaRotationSamples(Sample s1, Sample s2);
// Returns euler angles in degrees, as (z, y, x) from eulerAngles(2, 1, 0).
Eigen::Vector3d CalibrateRotation(const std::vector<Sample>& samples);
// Returns the translation in centimetres.
Eigen::Vector3d CalibrateTranslation(const std::vector<Sample>& samples, const Eigen::Matrix3d& rotation, double scale);

void TargetRates(const std::vector<Sample>& samples, std::vector<Eigen::Vector3d>& omega, std::vector<Eigen::Vector3d>& velocity);
std::vector<Sample> ShiftTargets(const std::vector<Sample>& samples, const std::vector<Eigen::Vector3d>& omega, const std::vector<Eigen::Vector3d>& velocity, double tauRot, double tauPos);
// Target-to-headset latency in seconds; both stay 0 when no clear minimum is found.
void EstimateTimeOffsets(const std::vector<Sample>& samples, double& tauRot, double& tauPos);
// Headset-space scale relative to lighthouse, or 0 when it can't be measured or is out of range.
double EstimateHmdSpaceScale(const std::vector<Sample> &samples, const Eigen::Matrix3d &rotation, double targetModelScale);
double SecondAxisVariance(const std::vector<Sample> &samples);
Eigen::Vector3d ComputeRefToTargetOffset(const std::vector<Sample> &samples, const Eigen::Matrix3d &calRot, const Eigen::Vector3d &calTrans, double calScale);
double RetargetingErrorRMS(const std::vector<Sample> &samples, const Eigen::Vector3d &hmdToTargetPos, const Eigen::Matrix3d &calRot, const Eigen::Vector3d &calTrans, double calScale);
