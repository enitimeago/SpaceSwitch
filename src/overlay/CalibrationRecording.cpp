// SPDX-License-Identifier: AGPL-3.0-only

#include "CalibrationRecording.h"

#include <charconv>
#include <ctime>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

static const char *const Header = "spaceswitch-calibration-recording";
static const char *const OutcomeNames[] = { "finished", "quality-too-low", "too-few-samples", "too-uniform", "tracking-lost" };

namespace
{
	// Both directions go through the same field list (Fields below), so they can't disagree.
	struct Writer
	{
		std::ostream &out;

		void Number(double value)
		{
			char buf[32];
			auto end = std::to_chars(buf, buf + sizeof buf, value).ptr;
			out << ' ';
			out.write(buf, end - buf);
		}
		void Field(const char *name, double value) { out << name; Number(value); out << '\n'; }
		void Field(const char *name, bool value) { out << name << (value ? " 1\n" : " 0\n"); }
		void Field(const char *name, size_t value) { out << name << ' ' << std::to_string(value) << '\n'; }
		void Field(const char *name, const std::string &value)
		{
			out << name << ' ';
			for (char c : value)
				out << (c == '\n' || c == '\r' ? ' ' : c);
			out << '\n';
		}
		void Field(const char *name, CalibrationRecording::Outcome value) { out << name << ' ' << OutcomeNames[(int)value] << '\n'; }
		template<int N>
		void Field(const char *name, const Eigen::Matrix<double, N, 1> &value)
		{
			out << name;
			for (int i = 0; i < N; i++)
				Number(value(i));
			out << '\n';
		}
	};

	struct Reader
	{
		std::istream &in;
		std::string error;

		// The rest of the next line, which must start with `name`.
		std::string Line(const char *name)
		{
			if (!error.empty())
				return {};
			std::string line;
			if (!std::getline(in, line))
			{
				error = std::string("file ends before ") + name;
				return {};
			}
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			if (line == name)
				return {}; // an empty value whose trailing space an editor trimmed
			const std::string prefix = std::string(name) + ' ';
			if (line.compare(0, prefix.size(), prefix) != 0)
			{
				error = std::string("expected ") + name + ", got: " + line.substr(0, 40);
				return {};
			}
			return line.substr(prefix.size());
		}
		// Exactly `count` space-separated numbers.
		template<class T>
		void Numbers(const char *name, T *values, int count)
		{
			const std::string line = Line(name);
			if (!error.empty())
				return;
			const char *p = line.data(), *end = p + line.size();
			for (int i = 0; i < count; i++)
			{
				if (i > 0 && (p == end || *p++ != ' '))
				{
					error = std::string("too few numbers in ") + name;
					return;
				}
				auto result = std::from_chars(p, end, values[i]);
				if (result.ec != std::errc())
				{
					error = std::string("bad number in ") + name;
					return;
				}
				p = result.ptr;
			}
			if (p != end)
				error = std::string("trailing text in ") + name;
		}
		void Field(const char *name, double &value) { Numbers(name, &value, 1); }
		void Field(const char *name, size_t &value) { Numbers(name, &value, 1); }
		void Field(const char *name, bool &value)
		{
			int number = 0;
			Numbers(name, &number, 1);
			if (error.empty() && number != 0 && number != 1)
				error = std::string("expected 0 or 1 in ") + name;
			value = number == 1;
		}
		void Field(const char *name, std::string &value) { value = Line(name); }
		void Field(const char *name, CalibrationRecording::Outcome &value)
		{
			const std::string text = Line(name);
			if (!error.empty())
				return;
			for (int i = 0; i < (int)std::size(OutcomeNames); i++)
				if (text == OutcomeNames[i])
				{
					value = (CalibrationRecording::Outcome)i;
					return;
				}
			error = "unknown outcome: " + text.substr(0, 40);
		}
		template<int N>
		void Field(const char *name, Eigen::Matrix<double, N, 1> &value) { Numbers(name, value.data(), N); }
	};

	template<class IO, class Recording>
	void Fields(IO &io, Recording &r)
	{
		io.Field("app-version", r.appVersion);
		io.Field("headset-model", r.headsetModel);
		io.Field("tracker-model", r.trackerModel);
		io.Field("sequence-start", r.sequenceStart);
		io.Field("sequence-seconds", r.sequenceSeconds);
		io.Field("no-head-tracker", r.inputs.noHeadTracker);
		io.Field("tracker-model-scale", r.inputs.trackerModelScale);
		io.Field("carried-headset-scale", r.inputs.carriedHeadsetScale);
		io.Field("saved-up-valid", r.inputs.savedUpValid);
		io.Field("saved-up", r.inputs.savedUp);
		io.Field("saved-up-sigma", r.inputs.savedUpSigma);
		io.Field("mount-was-refined", r.inputs.mountWasRefined);
		io.Field("stored-mount-rotation", r.inputs.storedMountRotation);
		io.Field("stored-mount-translation", r.inputs.storedMountTranslation);
		io.Field("outcome", r.outcome);
		io.Field("dropped-samples", r.droppedSamples);
		io.Field("tau-rot", r.result.tauRot);
		io.Field("tau-pos", r.result.tauPos);
		io.Field("headset-scale", r.result.headsetScale);
		io.Field("rotation", r.result.rotation);
		io.Field("translation", r.result.translation);
		io.Field("rms-error", r.result.rmsError);
		io.Field("mount-refined", r.result.mountRefined);
		io.Field("mount-rotation", r.result.mountRotation);
		io.Field("mount-translation", r.result.mountTranslation);
	}

	// time, then for the headset and the tracker: rotation (row by row) and translation.
	using SampleRow = Eigen::Matrix<double, 25, 1>;

	void PackPose(const Pose &pose, double *out)
	{
		for (int i = 0; i < 3; i++)
			for (int j = 0; j < 3; j++)
				*out++ = pose.rot(i, j);
		for (int i = 0; i < 3; i++)
			*out++ = pose.trans(i);
	}

	Pose UnpackPose(const double *in)
	{
		Pose pose;
		for (int i = 0; i < 3; i++)
			for (int j = 0; j < 3; j++)
				pose.rot(i, j) = *in++;
		for (int i = 0; i < 3; i++)
			pose.trans(i) = *in++;
		return pose;
	}
}

void WriteRecording(std::ostream &out, const CalibrationRecording &recording)
{
	Writer writer{ out };
	writer.Field(Header, (size_t)CalibrationRecording::FormatVersion);
	Fields(writer, recording);
	writer.Field("samples", recording.samples.size());
	for (auto &sample : recording.samples)
	{
		SampleRow row;
		row(0) = sample.time;
		PackPose(sample.ref, row.data() + 1);
		PackPose(sample.target, row.data() + 13);
		writer.Field("s", row);
	}
}

bool ReadRecording(std::istream &in, CalibrationRecording &recording, std::string &error)
{
	Reader reader{ in };
	size_t version = 0, count = 0;
	reader.Field(Header, version);
	if (reader.error.empty() && version != CalibrationRecording::FormatVersion)
		reader.error = "unsupported format version " + std::to_string(version);

	CalibrationRecording result;
	Fields(reader, result);
	reader.Field("samples", count);
	for (size_t i = 0; i < count && reader.error.empty(); i++)
	{
		SampleRow row;
		reader.Field("s", row);
		Sample sample(UnpackPose(row.data() + 1), UnpackPose(row.data() + 13));
		sample.time = row(0);
		result.samples.push_back(sample);
	}
	if (reader.error.empty() && result.droppedSamples > count)
		reader.error = "more samples dropped than recorded";

	error = reader.error;
	if (!error.empty())
		return false;
	result.result.ok = result.outcome == CalibrationRecording::Outcome::Finished;
	recording = std::move(result);
	return true;
}

std::filesystem::path SaveRecording(const std::filesystem::path &directory, const CalibrationRecording &recording)
{
	std::time_t now = std::time(nullptr);
	std::tm local = {};
	localtime_s(&local, &now);
	char stamp[32];
	std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);

	std::error_code ec;
	std::filesystem::path path = directory / (std::string("calibration-") + stamp + ".txt");
	for (int i = 2; std::filesystem::exists(path, ec); i++)
		path = directory / (std::string("calibration-") + stamp + "-" + std::to_string(i) + ".txt");

	std::ofstream out(path, std::ios::binary);
	WriteRecording(out, recording);
	out.close();
	if (!out)
	{
		std::filesystem::remove(path, ec);
		return {};
	}
	return path;
}
