// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#include "CalibrationSolver.h"

#include <algorithm>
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
	ds.valid = refA > 0.4 && targetA > 0.4 && ds.ref.norm() > 0.01 && ds.target.norm() > 0.01;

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
