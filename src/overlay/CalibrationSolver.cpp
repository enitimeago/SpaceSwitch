// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#include "CalibrationSolver.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>

#include <Dense>

static void DiscardSolverLog(const std::string &) { }
void (*SolverLog)(const std::string &msg) = DiscardSolverLog;

Eigen::Vector3d RotationVector(const Eigen::Matrix3d& rot)
{
	Eigen::AngleAxisd aa(rot);
	return aa.angle() * aa.axis();
}

double AngleFromRotationMatrix3(const Eigen::Matrix3d& rot)
{
	double c = (rot(0, 0) + rot(1, 1) + rot(2, 2) - 1.0) / 2.0;
	return acos(std::max(-1.0, std::min(1.0, c)));
}

DSample DeltaRotationSamples(Sample s1, Sample s2)
{
	// Difference in rotation between samples.
	auto dref = s1.ref.rot * s2.ref.rot.transpose();
	auto dtarget = s1.target.rot * s2.target.rot.transpose();

	// When stuck together, the two tracked objects rotate as a pair,
	// therefore their axes of rotation must be equal between any given pair of samples.
	DSample ds;
	ds.ref = RotationVector(dref);
	ds.target = RotationVector(dtarget);

	// Reject samples that were too close to each other.
	auto refA = AngleFromRotationMatrix3(dref);
	auto targetA = AngleFromRotationMatrix3(dtarget);
	// Half a turn one way is also half a turn the other way, so near 180 degrees a little noise can give the two
	// devices opposite axes. The margin has to exceed how far they disagree, which is a few degrees in practice.
	const double maxA = 170.0 * EIGEN_PI / 180.0;
	ds.valid = refA > 0.4 && targetA > 0.4 && refA < maxA && targetA < maxA && ds.ref.norm() > 0.01 && ds.target.norm() > 0.01;

	return ds;
}

Eigen::Vector3d CalibrateRotation(const std::vector<Sample>& samples)
{
	std::vector<DSample> deltas;

	for (size_t i = 0; i < samples.size(); i++)
	{
		for (size_t j = 0; j < i; j++)
		{
			auto delta = DeltaRotationSamples(samples[i], samples[j]);
			if (delta.valid)
				deltas.push_back(delta);
		}
	}
	char buf[256];
	snprintf(buf, sizeof buf, "Got %zd samples with %zd delta samples\n", samples.size(), deltas.size());
	SolverLog(buf);
	Eigen::MatrixXd refPoints(deltas.size(), 3), targetPoints(deltas.size(), 3);

	for (size_t i = 0; i < deltas.size(); i++)
	{
		refPoints.row(i) = deltas[i].ref;
		targetPoints.row(i) = deltas[i].target;
	}

	auto crossCV = refPoints.transpose() * targetPoints;

	Eigen::BDCSVD<Eigen::MatrixXd> bdcsvd;
	auto svd = bdcsvd.compute(crossCV, Eigen::ComputeThinU | Eigen::ComputeThinV);

	Eigen::Matrix3d i = Eigen::Matrix3d::Identity();
	if ((svd.matrixU() * svd.matrixV().transpose()).determinant() < 0)
	{
		i(2, 2) = -1;
	}

	Eigen::Matrix3d rot = svd.matrixV() * i * svd.matrixU().transpose();
	rot.transposeInPlace();

	Eigen::Vector3d euler = rot.eulerAngles(2, 1, 0) * 180.0 / EIGEN_PI;

	snprintf(buf, sizeof buf, "Calibrated rotation: yaw=%.2f pitch=%.2f roll=%.2f\n", euler[1], euler[2], euler[0]);
	SolverLog(buf);
	return euler;
}

static const double ScaleSpreadThreshold = 0.5;
const double MaxResidualError = 0.1;
const double MinCalibratedScale = 0.97;
const double MaxCalibratedScale = 1.03;

static Eigen::Vector3d SolveTranslation(const std::vector<Sample>& samples, const Eigen::Matrix3d& rotation, double scale)
{
	std::vector<std::pair<Eigen::Vector3d, Eigen::Matrix3d>> deltas;

	for (size_t i = 0; i < samples.size(); i++)
	{
		Sample s_i = samples[i];
		s_i.target.rot = rotation * s_i.target.rot;
		s_i.target.trans = scale * (rotation * s_i.target.trans);

		for (size_t j = 0; j < i; j++)
		{
			Sample s_j = samples[j];
			s_j.target.rot = rotation * s_j.target.rot;
			s_j.target.trans = scale * (rotation * s_j.target.trans);

			auto QAi = s_i.ref.rot.transpose();
			auto QAj = s_j.ref.rot.transpose();
			auto dQA = QAj - QAi;
			auto CA = QAj * (s_j.ref.trans - s_j.target.trans) - QAi * (s_i.ref.trans - s_i.target.trans);
			deltas.push_back(std::make_pair(CA, dQA));

			auto QBi = s_i.target.rot.transpose();
			auto QBj = s_j.target.rot.transpose();
			auto dQB = QBj - QBi;
			auto CB = QBj * (s_j.ref.trans - s_j.target.trans) - QBi * (s_i.ref.trans - s_i.target.trans);
			deltas.push_back(std::make_pair(CB, dQB));
		}
	}

	Eigen::VectorXd constants(deltas.size() * 3);
	Eigen::MatrixXd coefficients(deltas.size() * 3, 3);

	for (size_t i = 0; i < deltas.size(); i++)
	{
		for (int axis = 0; axis < 3; axis++)
		{
			constants(i * 3 + axis) = deltas[i].first(axis);
			coefficients.row(i * 3 + axis) = deltas[i].second.row(axis);
		}
	}

	return coefficients.bdcSvd(Eigen::ComputeThinU | Eigen::ComputeThinV).solve(constants);
}

Eigen::Vector3d CalibrateTranslation(const std::vector<Sample>& samples, const Eigen::Matrix3d& rotation, double scale)
{
	Eigen::Vector3d trans = SolveTranslation(samples, rotation, scale);
	auto transcm = trans * 100.0;

	char buf[256];
	snprintf(buf, sizeof buf, "Calibrated translation x=%.2f y=%.2f z=%.2f\n", transcm[0], transcm[1], transcm[2]);
	SolverLog(buf);
	return transcm;
}

static Eigen::Matrix3d ExpRotation(const Eigen::Vector3d& v)
{
	double a = v.norm();
	if (a < 1e-12)
		return Eigen::Matrix3d::Identity();
	return Eigen::AngleAxisd(a, v / a).toRotationMatrix();
}

void TargetRates(const std::vector<Sample>& samples, std::vector<Eigen::Vector3d>& omega, std::vector<Eigen::Vector3d>& velocity)
{
	omega.assign(samples.size(), Eigen::Vector3d::Zero());
	velocity.assign(samples.size(), Eigen::Vector3d::Zero());
	for (size_t i = 0; i < samples.size(); i++)
	{
		size_t a = i > 0 ? i - 1 : i, b = i + 1 < samples.size() ? i + 1 : i;
		double dt = samples[b].time - samples[a].time;
		if (dt <= 1e-4 || dt > 0.3)
			continue;
		omega[i] = RotationVector(samples[b].target.rot * samples[a].target.rot.transpose()) / dt;
		velocity[i] = (samples[b].target.trans - samples[a].target.trans) / dt;
	}
}

std::vector<Sample> ShiftTargets(const std::vector<Sample>& samples, const std::vector<Eigen::Vector3d>& omega, const std::vector<Eigen::Vector3d>& velocity, double tauRot, double tauPos)
{
	std::vector<Sample> out = samples;
	for (size_t i = 0; i < out.size(); i++)
	{
		out[i].target.rot = ExpRotation(omega[i] * tauRot) * out[i].target.rot;
		out[i].target.trans += velocity[i] * tauPos;
	}
	return out;
}

static bool RotationFit(const std::vector<Sample>& samples, Eigen::Matrix3d& rot, double& residual)
{
	std::vector<DSample> deltas;
	for (size_t i = 0; i < samples.size(); i++)
		for (size_t j = 0; j < i; j++)
		{
			auto delta = DeltaRotationSamples(samples[i], samples[j]);
			if (delta.valid)
				deltas.push_back(delta);
		}
	if (deltas.size() < 10)
		return false;

	Eigen::Matrix3d cross = Eigen::Matrix3d::Zero();
	for (auto& d : deltas)
		cross += d.ref * d.target.transpose();
	Eigen::JacobiSVD<Eigen::Matrix3d> svd(cross, Eigen::ComputeFullU | Eigen::ComputeFullV);
	Eigen::Matrix3d i = Eigen::Matrix3d::Identity();
	if ((svd.matrixU() * svd.matrixV().transpose()).determinant() < 0)
		i(2, 2) = -1;
	rot = (svd.matrixV() * i * svd.matrixU().transpose()).transpose();

	double sum = 0.0;
	for (auto& d : deltas)
		sum += (d.ref - rot * d.target).squaredNorm();
	residual = sum / deltas.size();
	return true;
}

static double TranslationFitResidual(const std::vector<Sample>& samples, const Eigen::Matrix3d& rotation)
{
	Eigen::Matrix3d AtA = Eigen::Matrix3d::Zero();
	Eigen::Vector3d Atb = Eigen::Vector3d::Zero();
	for (size_t i = 0; i < samples.size(); i++)
	{
		Eigen::Matrix3d QAi = samples[i].ref.rot.transpose();
		Eigen::Matrix3d QBi = (rotation * samples[i].target.rot).transpose();
		Eigen::Vector3d Di = samples[i].ref.trans - rotation * samples[i].target.trans;
		for (size_t j = 0; j < i; j++)
		{
			Eigen::Matrix3d QAj = samples[j].ref.rot.transpose();
			Eigen::Matrix3d QBj = (rotation * samples[j].target.rot).transpose();
			Eigen::Vector3d Dj = samples[j].ref.trans - rotation * samples[j].target.trans;
			Eigen::Matrix3d dQA = QAj - QAi, dQB = QBj - QBi;
			Eigen::Vector3d CA = QAj * Dj - QAi * Di, CB = QBj * Dj - QBi * Di;
			AtA += dQA.transpose() * dQA + dQB.transpose() * dQB;
			Atb += dQA.transpose() * CA + dQB.transpose() * CB;
		}
	}
	Eigen::Vector3d tc = AtA.fullPivLu().solve(Atb);

	Eigen::Vector3d mount = Eigen::Vector3d::Zero();
	for (auto& s : samples)
	{
		Eigen::Matrix3d trackerRot = rotation * s.target.rot;
		mount += trackerRot.transpose() * (s.ref.trans - (rotation * s.target.trans + tc));
	}
	mount /= (double)samples.size();

	double sum = 0.0;
	for (auto& s : samples)
		sum += (rotation * s.target.trans + tc + rotation * s.target.rot * mount - s.ref.trans).squaredNorm();
	return sum / samples.size();
}

static bool GridMinimum(const std::vector<double>& grid, const std::vector<double>& values, double& best)
{
	size_t k = std::min_element(values.begin(), values.end()) - values.begin();
	if (k == 0 || k + 1 >= values.size())
		return false;
	best = grid[k];
	double a = values[k - 1], b = values[k], c = values[k + 1];
	double den = a - 2.0 * b + c;
	if (den > 0.0)
		best += 0.5 * (a - c) / den * (grid[k + 1] - grid[k]);
	return true;
}

void EstimateTimeOffsets(const std::vector<Sample>& samples, double& tauRot, double& tauPos)
{
	tauRot = 0.0;
	tauPos = 0.0;

	std::vector<Eigen::Vector3d> omegaAll, velocityAll;
	TargetRates(samples, omegaAll, velocityAll);

	size_t stride = samples.size() > 240 ? (samples.size() + 239) / 240 : 1;
	std::vector<Sample> sub;
	std::vector<Eigen::Vector3d> omega, velocity;
	for (size_t i = 0; i < samples.size(); i += stride)
	{
		sub.push_back(samples[i]);
		omega.push_back(omegaAll[i]);
		velocity.push_back(velocityAll[i]);
	}

	std::vector<double> grid, rotResidual;
	for (double tau = -0.05; tau <= 0.15001; tau += 0.004)
	{
		Eigen::Matrix3d rot;
		double r;
		if (!RotationFit(ShiftTargets(sub, omega, velocity, tau, 0.0), rot, r))
			return;
		grid.push_back(tau);
		rotResidual.push_back(r);
	}

	double bestRot;
	if (!GridMinimum(grid, rotResidual, bestRot))
	{
		SolverLog("Time offset between headset and tracker not found, calibrating without it\n");
		return;
	}

	Eigen::Matrix3d rot;
	double rotAtBest = 0.0, rotAtZero = 0.0;
	RotationFit(sub, rot, rotAtZero);
	RotationFit(ShiftTargets(sub, omega, velocity, bestRot, 0.0), rot, rotAtBest);

	std::vector<double> posResidual;
	for (double tau : grid)
		posResidual.push_back(TranslationFitResidual(ShiftTargets(sub, omega, velocity, bestRot, tau), rot));

	double bestPos = 0.0;
	bool havePos = GridMinimum(grid, posResidual, bestPos);

	tauRot = bestRot;
	tauPos = havePos ? bestPos : 0.0;

	char buf[256];
	snprintf(buf, sizeof buf, "Time offset between headset and tracker: rotation %.1f ms, position %.1f ms (rotation fit %.3f -> %.3f deg rms)\n",
		tauRot * 1000.0, tauPos * 1000.0, std::sqrt(rotAtZero) * 180.0 / EIGEN_PI, std::sqrt(rotAtBest) * 180.0 / EIGEN_PI);
	SolverLog(buf);
}

double EstimateHmdSpaceScale(const std::vector<Sample> &samples, const Eigen::Matrix3d &rotation, double targetModelScale)
{
	Eigen::Vector3d centroid = Eigen::Vector3d::Zero();
	for (auto &sample : samples)
		centroid += rotation * sample.target.trans;
	centroid /= (double)samples.size();

	double spread = 0;
	for (auto &sample : samples)
		spread += (rotation * sample.target.trans - centroid).squaredNorm();
	spread = std::sqrt(spread / (double)samples.size());

	char buf[256];
	if (spread < ScaleSpreadThreshold)
	{
		snprintf(buf, sizeof buf, "Headset scale not measured (movement spread %.2f m, needs %.1f m of walking)\n", spread, ScaleSpreadThreshold);
		SolverLog(buf);
		return 0.0;
	}

	Eigen::MatrixXd coefficients(samples.size() * 3, 7);
	Eigen::VectorXd constants(samples.size() * 3);

	for (size_t i = 0; i < samples.size(); i++)
	{
		Eigen::Vector3d rotatedPos = rotation * samples[i].target.trans;
		Eigen::Matrix3d rotatedRot = rotation * samples[i].target.rot;

		coefficients.block<3, 1>(i * 3, 0) = rotatedPos;
		coefficients.block<3, 3>(i * 3, 1) = Eigen::Matrix3d::Identity();
		coefficients.block<3, 3>(i * 3, 4) = rotatedRot;
		constants.segment<3>(i * 3) = samples[i].ref.trans;
	}

	Eigen::VectorXd result = coefficients.bdcSvd(Eigen::ComputeThinU | Eigen::ComputeThinV).solve(constants);
	double fittedScale = result(0);

	if (fittedScale < MinCalibratedScale || fittedScale > MaxCalibratedScale)
	{
		snprintf(buf, sizeof buf, "Fitted headset scale %.5f is outside %.2f..%.2f, not used\n", fittedScale, MinCalibratedScale, MaxCalibratedScale);
		SolverLog(buf);
		return 0.0;
	}

	snprintf(buf, sizeof buf, "Fitted headset space scale relative to lighthouse: %.5f (%+.2f%%) from %.2f m of movement, implied absolute headset scale: %.5f\n",
		fittedScale, (fittedScale - 1.0) * 100.0, spread, fittedScale / targetModelScale);
	SolverLog(buf);
	return fittedScale;
}

const double AxisVarianceThreshold = 0.0005;

double SecondAxisVariance(const std::vector<Sample> &samples)
{
	std::vector<Eigen::Vector4d> points;
	points.reserve(samples.size());
	Eigen::Vector4d mean = Eigen::Vector4d::Zero();

	for (auto &sample : samples)
	{
		Eigen::Quaterniond q(sample.target.rot);
		if (q.w() < 0)
			q.coeffs() = -q.coeffs();

		Eigen::Vector4d point(q.w(), q.x(), q.y(), q.z());
		mean += point;
		points.push_back(point);
	}

	if (points.empty())
		return 0.0;

	mean /= (double)points.size();

	Eigen::Matrix4d cov = Eigen::Matrix4d::Zero();
	for (auto &point : points)
	{
		Eigen::Vector4d d = point - mean;
		cov += d * d.transpose();
	}
	cov /= (double)points.size();

	Eigen::SelfAdjointEigenSolver<Eigen::Matrix4d> solver(cov);
	return solver.eigenvalues()(1);
}

namespace
{
	struct ModelScaleEntry
	{
		const char *pattern;
		double scale;
	};

	const ModelScaleEntry ModelScales[] = {
		{ "tundra tracker",           0.9969 	},  	// Tundra Tracker
		{ "vive tracker 3.0 mv",      1.0034 	},  	// HTC Vive Tracker 3.0
		{ "vive tracker mv",          1.00585 	}, 		// HTC Vive Tracker 1.0 / 2018
	};
}

double TrackerModelScale(std::string model)
{
	std::transform(model.begin(), model.end(), model.begin(),
		[](unsigned char c) { return (char)std::tolower(c); });

	for (auto &entry : ModelScales)
	{
		if (model.find(entry.pattern) != std::string::npos)
			return entry.scale;
	}

	return 0.0;
}

double DeviceScale(double calibratedScale, double knownModelScale, double targetModelScale)
{
	return calibratedScale * (knownModelScale > 0.0 ? knownModelScale : targetModelScale) / targetModelScale;
}

const size_t MinCalibrationSamples = 40;
const int MaxCoplanarRetries = 10;

SampleCheck CheckSamples(std::vector<Sample> &samples, int &retries)
{
	SampleCheck check;
	if (samples.size() < MinCalibrationSamples)
	{
		check.verdict = SampleCheck::Verdict::TooFewSamples;
		return check;
	}

	check.axisVariance = SecondAxisVariance(samples);
	if (check.axisVariance < AxisVarianceThreshold)
	{
		if (++retries >= MaxCoplanarRetries)
		{
			check.verdict = SampleCheck::Verdict::TooUniform;
			return check;
		}

		check.verdict = SampleCheck::Verdict::Retry;
		check.dropped = samples.size() / 4;
		samples.erase(samples.begin(), samples.begin() + check.dropped);
		return check;
	}

	retries = 0;
	return check;
}

Eigen::Vector3d ComputeRefToTargetOffset(const std::vector<Sample> &samples, const Eigen::Matrix3d &calRot, const Eigen::Vector3d &calTrans, double calScale)
{
	Eigen::Vector3d accum = Eigen::Vector3d::Zero();

	for (auto &sample : samples)
		accum += sample.ref.rot.transpose() * (calScale * (calRot * sample.target.trans) + calTrans - sample.ref.trans);

	return accum / (double)samples.size();
}

double RetargetingErrorRMS(const std::vector<Sample> &samples, const Eigen::Vector3d &hmdToTargetPos, const Eigen::Matrix3d &calRot, const Eigen::Vector3d &calTrans, double calScale)
{
	double accum = 0;

	for (auto &sample : samples)
		accum += (calScale * (calRot * sample.target.trans) + calTrans - (sample.ref.rot * hmdToTargetPos + sample.ref.trans)).squaredNorm();

	return std::sqrt(accum / (double)samples.size());
}

Eigen::Matrix3d RotationFromEuler(const Eigen::Vector3d &degrees)
{
	Eigen::Vector3d e = degrees * EIGEN_PI / 180.0;
	return (Eigen::AngleAxisd(e(0), Eigen::Vector3d::UnitZ()) *
		Eigen::AngleAxisd(e(1), Eigen::Vector3d::UnitY()) *
		Eigen::AngleAxisd(e(2), Eigen::Vector3d::UnitX())).toRotationMatrix();
}

static Eigen::Matrix3d YawRotation(double angle)
{
	return Eigen::AngleAxisd(angle, Eigen::Vector3d::UnitY()).toRotationMatrix();
}

static double YawBetween(const Eigen::Matrix3d &rot, const Eigen::Matrix3d &base)
{
	Eigen::Matrix3d y = rot * base.transpose();
	return std::atan2(y(0, 2) - y(2, 0), y(0, 0) + y(2, 2));
}

static Eigen::Matrix3d ShortestArc(const Eigen::Vector3d &from, const Eigen::Vector3d &to)
{
	Eigen::Vector3d a = from.normalized(), b = to.normalized();
	Eigen::Vector3d axis = a.cross(b);
	double s = axis.norm(), c = a.dot(b);
	if (s < 1e-15)
		return Eigen::Matrix3d::Identity();
	return Eigen::AngleAxisd(std::atan2(s, c), axis / s).toRotationMatrix();
}

double AngleBetween(const Eigen::Vector3d &a, const Eigen::Vector3d &b)
{
	return std::atan2(a.cross(b).norm(), a.dot(b));
}

static std::vector<DSample> RotationPairs(const std::vector<Sample> &samples)
{
	std::vector<DSample> pairs;
	for (size_t i = 0; i < samples.size(); i++)
		for (size_t j = 0; j < i; j++)
		{
			auto delta = DeltaRotationSamples(samples[i], samples[j]);
			if (delta.valid)
				pairs.push_back(delta);
		}
	return pairs;
}

static Eigen::Matrix3d YawFromRotationAxes(const std::vector<DSample> &pairs, const Eigen::Matrix3d &level)
{
	double a = 0.0, b = 0.0;
	for (auto &p : pairs)
	{
		Eigen::Vector3d v = level * p.target;
		a += p.ref.x() * v.x() + p.ref.z() * v.z();
		b += p.ref.x() * v.z() - p.ref.z() * v.x();
	}
	return YawRotation(std::atan2(b, a)) * level;
}

static Eigen::Matrix3d YawFromPositions(const std::vector<Sample> &samples, const Eigen::Matrix3d &level)
{
	Eigen::Matrix<double, 8, 8> AtA = Eigen::Matrix<double, 8, 8>::Zero();
	Eigen::Matrix<double, 8, 1> Atb = Eigen::Matrix<double, 8, 1>::Zero();
	for (auto &s : samples)
	{
		Eigen::Vector3d v = level * s.target.trans, p = s.ref.trans;
		const Eigen::Matrix3d &q = s.ref.rot;
		Eigen::Matrix<double, 3, 8> A = Eigen::Matrix<double, 3, 8>::Zero();
		Eigen::Vector3d b;
		A(0, 0) = v.x(); A(0, 1) = v.z(); A(0, 2) = 1.0; A.block<1, 3>(0, 5) = -q.row(0); b(0) = p.x();
		A(1, 3) = 1.0; A.block<1, 3>(1, 5) = -q.row(1); b(1) = p.y() - v.y();
		A(2, 0) = v.z(); A(2, 1) = -v.x(); A(2, 4) = 1.0; A.block<1, 3>(2, 5) = -q.row(2); b(2) = p.z();
		AtA += A.transpose() * A;
		Atb += A.transpose() * b;
	}
	Eigen::Matrix<double, 8, 1> x = AtA.fullPivLu().solve(Atb);
	return YawRotation(std::atan2(x(1), x(0))) * level;
}

static Eigen::Matrix3d FuseYaw(const std::vector<DSample> &pairs, const std::vector<Sample> &samples, const Eigen::Matrix3d &fromAxes, const Eigen::Matrix3d &fromPositions, const Eigen::Matrix3d &level, double &axesWeight)
{
	double er = 0.0, sr = 0.0;
	for (auto &p : pairs)
	{
		Eigen::Vector3d v = fromAxes * p.target;
		er += (p.ref - v).squaredNorm();
		sr += v.x() * v.x() + v.z() * v.z();
	}
	double varAxes = er / (std::max)(sr, 1e-12);

	Eigen::Matrix<double, 6, 6> AtA = Eigen::Matrix<double, 6, 6>::Zero();
	Eigen::Matrix<double, 6, 1> Atb = Eigen::Matrix<double, 6, 1>::Zero();
	Eigen::Vector3d center = Eigen::Vector3d::Zero();
	for (auto &s : samples)
	{
		Eigen::Matrix<double, 3, 6> A;
		A.block<3, 3>(0, 0) = Eigen::Matrix3d::Identity();
		A.block<3, 3>(0, 3) = -s.ref.rot;
		Eigen::Vector3d b = s.ref.trans - fromPositions * s.target.trans;
		AtA += A.transpose() * A;
		Atb += A.transpose() * b;
		center += fromPositions * s.target.trans;
	}
	Eigen::Matrix<double, 6, 1> td = AtA.fullPivLu().solve(Atb);
	center /= (double)samples.size();
	double ep = 0.0, sp = 0.0;
	for (auto &s : samples)
	{
		Eigen::Vector3d v = fromPositions * s.target.trans;
		ep += (s.ref.trans - (v + td.head<3>() - s.ref.rot * td.tail<3>())).squaredNorm();
		Eigen::Vector3d d = v - center;
		sp += d.x() * d.x() + d.z() * d.z();
	}
	double varPositions = ep / (std::max)(sp, 1e-12);

	axesWeight = varAxes + varPositions > 0.0 ? varPositions / (varAxes + varPositions) : 0.5;
	double ya = YawBetween(fromAxes, level), yp = YawBetween(fromPositions, level);
	return YawRotation(ya + (1.0 - axesWeight) * std::remainder(yp - ya, 2.0 * EIGEN_PI)) * level;
}

static Eigen::Matrix3d LevelledRotation(const SolveInputs &inputs, const std::vector<Sample> &samples, const Eigen::Matrix3d &fullRot)
{
	auto pairs = RotationPairs(samples);
	if (pairs.size() < 10)
		return fullRot;

	double er = 0.0, sr = 0.0;
	for (auto &p : pairs)
	{
		er += (p.ref - fullRot * p.target).squaredNorm();
		sr += p.target.squaredNorm();
	}
	double calVar = er / (std::max)(sr, 1e-12);

	const Eigen::Vector3d priorUp = inputs.savedUp;
	const double priorSigma = inputs.savedUpSigma;
	double priorVar = priorSigma * priorSigma;
	double calWeight = priorVar / (priorVar + calVar);
	Eigen::Vector3d calUp = fullRot.transpose() * Eigen::Vector3d::UnitY();
	Eigen::Vector3d up = (calWeight * calUp + (1.0 - calWeight) * priorUp).normalized();
	Eigen::Matrix3d level = ShortestArc(up, Eigen::Vector3d::UnitY());

	double axesWeight = 0.5;
	Eigen::Matrix3d rot = FuseYaw(pairs, samples, YawFromRotationAxes(pairs, level), YawFromPositions(samples, level), level, axesWeight);

	const double deg = 180.0 / EIGEN_PI;
	char buf[320];
	snprintf(buf, sizeof buf, "Levelled with %s: measured tilt %.2f deg, reference tilt %.2f deg (+-%.2f), used %.2f deg; yaw %.0f%% from head turns, %.0f%% from head movement\n",
		inputs.savedUpValid ? "the saved world tilt" : "lighthouse gravity",
		AngleBetween(calUp, Eigen::Vector3d::UnitY()) * deg, AngleBetween(priorUp, Eigen::Vector3d::UnitY()) * deg, priorSigma * deg,
		AngleBetween(up, Eigen::Vector3d::UnitY()) * deg, axesWeight * 100.0, (1.0 - axesWeight) * 100.0);
	SolverLog(buf);
	return rot;
}

// https://stackoverflow.com/questions/12374087/average-of-multiple-quaternions/27410865
static void ComputeRelativeOffset(const SolveInputs &inputs, SolveResult &result, const std::vector<Sample> &samples, const Eigen::Matrix3d &calRot, const Eigen::Vector3d &calTrans, double calScale)
{
	if (samples.empty())
		return;

	Eigen::Matrix4d quatAccum = Eigen::Matrix4d::Zero();
	Eigen::Vector3d transAccum = Eigen::Vector3d::Zero();

	for (auto &sample : samples)
	{
		Eigen::Matrix3d trackerRot = calRot * sample.target.rot;
		Eigen::Vector3d trackerTrans = calScale * (calRot * sample.target.trans) + calTrans;

		Eigen::Matrix3d offsetRot = trackerRot.transpose() * sample.ref.rot;
		Eigen::Vector3d offsetTrans = trackerRot.transpose() * (sample.ref.trans - trackerTrans);

		Eigen::Quaterniond q(offsetRot);
		Eigen::Vector4d v(q.w(), q.x(), q.y(), q.z());
		quatAccum += v * v.transpose();
		transAccum += offsetTrans;
	}

	Eigen::SelfAdjointEigenSolver<Eigen::Matrix4d> solver(quatAccum);
	Eigen::Vector4d avg = solver.eigenvectors().col(3).normalized();

	Eigen::Quaterniond q(avg(0), avg(1), avg(2), avg(3));
	q.normalize();
	if (q.w() < 0)
		q.coeffs() = -q.coeffs();

	transAccum /= (double)samples.size();

	if (inputs.mountWasRefined)
	{
		Eigen::Quaterniond stored(inputs.storedMountRotation(0), inputs.storedMountRotation(1), inputs.storedMountRotation(2), inputs.storedMountRotation(3));
		Eigen::Vector3d storedT = inputs.storedMountTranslation;
		double angDeg = stored.angularDistance(q) * 180.0 / EIGEN_PI;
		double transM = (storedT - transAccum).norm();
		if (angDeg < 5.0 && transM < 0.03)
		{
			char buf[256];
			snprintf(buf, sizeof buf, "Keeping refined mount offset (fresh measurement differs %.1f mm / %.2f deg)\n", transM * 1000.0, angDeg);
			SolverLog(buf);
			result.mountRotation = inputs.storedMountRotation;
			result.mountTranslation = inputs.storedMountTranslation;
			result.mountRefined = true;
			return;
		}
		SolverLog("Refined mount offset discarded, tracker seems to have been remounted\n");
	}

	result.mountRotation = { q.w(), q.x(), q.y(), q.z() };
	result.mountTranslation = transAccum;
	result.mountRefined = false;
}

SolveResult SolveCalibration(std::vector<Sample> samples, const SolveInputs &inputs)
{
	SolveResult result;
	char buf[256];

	EstimateTimeOffsets(samples, result.tauRot, result.tauPos);
	if (result.tauRot != 0.0 || result.tauPos != 0.0)
	{
		std::vector<Eigen::Vector3d> omega, velocity;
		TargetRates(samples, omega, velocity);
		samples = ShiftTargets(samples, omega, velocity, result.tauRot, result.tauPos);
	}

	result.rotation = CalibrateRotation(samples);
	Eigen::Matrix3d calRot = RotationFromEuler(result.rotation);

	const double calScale = 1.0;
	double fittedHmdScale = EstimateHmdSpaceScale(samples, calRot, inputs.trackerModelScale);
	if (fittedHmdScale > 0.0)
		result.headsetScale = fittedHmdScale;
	else
	{
		result.headsetScale = inputs.carriedHeadsetScale * inputs.trackerModelScale;
		snprintf(buf, sizeof buf, "Keeping the headset scale %.5f (absolute %.5f)\n", result.headsetScale, inputs.carriedHeadsetScale);
		SolverLog(buf);
	}

	for (auto &sample : samples)
		sample.ref.trans /= result.headsetScale;

	if (inputs.noHeadTracker)
	{
		calRot = LevelledRotation(inputs, samples, calRot);
		result.rotation = calRot.eulerAngles(2, 1, 0) * 180.0 / EIGEN_PI;
		calRot = RotationFromEuler(result.rotation);
	}

	result.translation = CalibrateTranslation(samples, calRot, calScale);
	Eigen::Vector3d calTransM = result.translation * 0.01;

	Eigen::Vector3d hmdToTarget = ComputeRefToTargetOffset(samples, calRot, calTransM, calScale);
	result.rmsError = RetargetingErrorRMS(samples, hmdToTarget, calRot, calTransM, calScale);
	snprintf(buf, sizeof buf, "Calibration residual error (RMS): %.1f mm\n", result.rmsError * 1000.0);
	SolverLog(buf);

	if (result.rmsError > MaxResidualError)
		return result;

	ComputeRelativeOffset(inputs, result, samples, calRot, calTransM, calScale);

	for (auto &sample : samples)
		result.spot += sample.target.trans;
	result.spot /= (double)samples.size();

	result.ok = true;
	return result;
}
