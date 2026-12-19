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

// Everything the solve needs besides the samples.
struct SolveInputs
{
	bool noHeadTracker = false;             // level against gravity instead of trusting the measured tilt
	double trackerModelScale = 1.0;
	double carriedHeadsetScale = 1.0;       // absolute; used when no scale can be fitted
	bool savedUpValid = false;              // whether `savedUp` comes from tilt history or is the default
	Eigen::Vector3d savedUp = Eigen::Vector3d::UnitY();
	double savedUpSigma = 0.4 * EIGEN_PI / 180.0;   // radians
	bool mountWasRefined = false;           // the stored mount is kept if the new measurement is close to it
	Eigen::Vector4d storedMountRotation{ 1, 0, 0, 0 };   // w, x, y, z
	Eigen::Vector3d storedMountTranslation = Eigen::Vector3d::Zero();
};

struct SolveResult
{
	bool ok = false;                        // false when the residual is too high to use; mount and spot are then unset
	double tauRot = 0.0, tauPos = 0.0;      // target-to-headset latency in seconds, 0 when not found
	double headsetScale = 1.0;
	Eigen::Vector3d rotation = Eigen::Vector3d::Zero();      // euler degrees, z y x
	Eigen::Vector3d translation = Eigen::Vector3d::Zero();   // centimetres
	double rmsError = 0.0;                                   // metres
	bool mountRefined = false;                               // the stored mount was kept
	Eigen::Vector4d mountRotation{ 1, 0, 0, 0 };             // headset relative to the tracker; w, x, y, z
	Eigen::Vector3d mountTranslation = Eigen::Vector3d::Zero();
	Eigen::Vector3d spot = Eigen::Vector3d::Zero();          // mean tracker position, in lighthouse space

	double PositionLatency() const { return tauPos != 0.0 ? tauPos : tauRot; }
};

// Receives the solver's progress and diagnostic lines. Calibration.cpp points it at CalCtx.Log.
extern void (*SolverLog)(const std::string &msg);

extern const double AxisVarianceThreshold;
// Fitted headset scales outside this range are rejected.
extern const double MinCalibratedScale, MaxCalibratedScale;
// A solve with a higher RMS residual (metres) than this is rejected.
extern const double MaxResidualError;

// Lighthouse tracker models whose reported distances are off by a known factor. Returns the factor for a model
// number that contains one of the table's patterns (case ignored, first match wins), or 0 for any other model.
double TrackerModelScale(std::string modelNumber);
// The scale sent to the driver for a device in the calibrated tracking system: `calibratedScale`, corrected for
// how the device's known model scale differs from that of the tracker the calibration was made with. A device of
// unknown model (`knownModelScale` 0) gets `calibratedScale` as it is. `targetModelScale` must be above 0: an
// unknown calibrated tracker is stored as 1.
double DeviceScale(double calibratedScale, double knownModelScale, double targetModelScale);

// What CalibrationTick does with the samples once the sequence time is up, before SolveCalibration.
extern const size_t MinCalibrationSamples;
extern const int MaxCoplanarRetries;
struct SampleCheck
{
	enum class Verdict
	{
		Solve,          // enough samples with enough rotation variety
		TooFewSamples,  // fewer than MinCalibrationSamples: give up
		Retry,          // rotation too uniform: the oldest quarter was dropped, keep sampling
		TooUniform,     // rotation too uniform MaxCoplanarRetries times in a row: give up
	};
	Verdict verdict = Verdict::Solve;
	double axisVariance = 0.0;   // SecondAxisVariance, unless the verdict is TooFewSamples
	size_t dropped = 0;          // samples taken off the front on Retry
};
// `retries` counts the uniform checks in a row; it is reset on Solve and left as it is on giving up.
SampleCheck CheckSamples(std::vector<Sample> &samples, int &retries);

// The whole solve, for samples that CheckSamples passed. The rest of this header is its steps.
SolveResult SolveCalibration(std::vector<Sample> samples, const SolveInputs &inputs);

Eigen::Matrix3d RotationFromEuler(const Eigen::Vector3d &degrees);   // z y x, as in SolveResult::rotation
double AngleBetween(const Eigen::Vector3d &a, const Eigen::Vector3d &b);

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
