// SPDX-License-Identifier: AGPL-3.0-only
// The calibration recording format: exact round trips, and refusing files that are incomplete or foreign.
#include "CalibrationRecording.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>

static int failures = 0;
static void expect(bool ok, const char* what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) ++failures;
}

// Every field gets its own value, so a field read into the wrong place shows up.
static CalibrationRecording Example()
{
	CalibrationRecording r;
	r.appVersion = "9";
	r.headsetModel = "Some Headset 2";
	r.trackerModel = "";
	r.sequenceStart = 1234.1;
	r.sequenceSeconds = 12.0;
	r.inputs.noHeadTracker = true;
	r.inputs.trackerModelScale = 1.0034;
	r.inputs.carriedHeadsetScale = 0.9981;
	r.inputs.savedUpValid = true;
	r.inputs.savedUp = { 0.01, 0.9999, -0.02 };
	r.inputs.savedUpSigma = 0.1 + 0.2;
	r.inputs.mountWasRefined = true;
	r.inputs.storedMountRotation = { 0.5, -0.5, 0.25, 1.0 / 3.0 };
	r.inputs.storedMountTranslation = { 0.011, 0.012, 0.013 };
	r.outcome = CalibrationRecording::Outcome::QualityTooLow;
	r.droppedSamples = 1;
	r.result.tauRot = 0.021;
	r.result.tauPos = -0.022;
	r.result.headsetScale = 1.0021;
	r.result.rotation = { 35, -4, 3 };
	r.result.translation = { 42, -7, 130 };
	r.result.rmsError = std::numeric_limits<double>::denorm_min();
	r.result.mountRefined = true;
	r.result.mountRotation = { 0.1, 0.2, 0.3, 0.4 };
	r.result.mountTranslation = { 0.021, 0.022, 0.023 };
	for (int n = 0; n < 3; n++)
	{
		Sample s;
		s.valid = true;
		s.time = 1234.1 + n * 0.05;
		for (int i = 0; i < 3; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				s.ref.rot(i, j) = (float)(n + i * 0.1 + j * 0.01);
				s.target.rot(i, j) = -(float)(n + i * 0.1 + j * 0.01);
			}
			s.ref.trans(i) = n + i / 7.0;
			s.target.trans(i) = n - i / 7.0;
		}
		r.samples.push_back(s);
	}
	return r;
}

static std::string Text(const CalibrationRecording& r)
{
	std::ostringstream out;
	WriteRecording(out, r);
	return out.str();
}
static bool Reads(const std::string& text, CalibrationRecording& r)
{
	std::istringstream in(text);
	std::string error;
	const bool ok = ReadRecording(in, r, error);
	if (!ok) std::printf("     (%s)\n", error.c_str());
	return ok && error.empty();
}

int main()
{
	const CalibrationRecording want = Example();
	const std::string text = Text(want);

	CalibrationRecording got;
	expect(Reads(text, got), "reads what it writes");
	expect(got.appVersion == want.appVersion && got.headsetModel == want.headsetModel && got.trackerModel == want.trackerModel, "strings, including an empty one");
	expect(got.sequenceStart == want.sequenceStart && got.sequenceSeconds == want.sequenceSeconds, "sequence timing");
	expect(got.inputs.noHeadTracker && got.inputs.trackerModelScale == want.inputs.trackerModelScale && got.inputs.carriedHeadsetScale == want.inputs.carriedHeadsetScale, "mode and scales");
	expect(got.inputs.savedUpValid && got.inputs.savedUp == want.inputs.savedUp && got.inputs.savedUpSigma == want.inputs.savedUpSigma, "saved world up");
	expect(got.inputs.mountWasRefined && got.inputs.storedMountRotation == want.inputs.storedMountRotation && got.inputs.storedMountTranslation == want.inputs.storedMountTranslation, "stored mount");
	expect(got.outcome == want.outcome && got.droppedSamples == 1, "outcome");
	expect(got.result.tauRot == want.result.tauRot && got.result.tauPos == want.result.tauPos && got.result.headsetScale == want.result.headsetScale, "latency and headset scale");
	expect(got.result.rotation == want.result.rotation && got.result.translation == want.result.translation && got.result.rmsError == want.result.rmsError, "transform and residual");
	expect(got.result.mountRefined && got.result.mountRotation == want.result.mountRotation && got.result.mountTranslation == want.result.mountTranslation, "resulting mount");
	bool same = got.samples.size() == want.samples.size();
	for (size_t i = 0; same && i < want.samples.size(); i++)
	{
		const Sample &a = got.samples[i], &b = want.samples[i];
		same = a.valid && a.time == b.time && a.ref.rot == b.ref.rot && a.ref.trans == b.ref.trans && a.target.rot == b.target.rot && a.target.trans == b.target.trans;
	}
	expect(same, "samples are bit-exact");
	expect(Text(got) == text, "writing it again gives the same file");

	std::string crlf;
	for (char c : text) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
	expect(Reads(crlf, got), "survives a CRLF checkout");

	std::string trimmed = text;
	trimmed.replace(trimmed.find("tracker-model \n"), 15, "tracker-model\n");
	expect(Reads(trimmed, got) && got.trackerModel.empty() && Text(got) == text, "survives trimmed trailing spaces");
	trimmed = text;
	trimmed.replace(trimmed.find("rms-error "), trimmed.find('\n', trimmed.find("rms-error ")) - trimmed.find("rms-error "), "rms-error");
	CalibrationRecording ignored;
	expect(!Reads(trimmed, ignored), "rejects a missing number");

	CalibrationRecording untouched;
	untouched.appVersion = "before";
	expect(!Reads("", untouched), "rejects an empty file");
	expect(!Reads(text.substr(0, text.rfind("s ")), untouched), "rejects a missing sample");
	expect(!Reads(text.substr(0, text.size() - 30), untouched), "rejects a cut-off sample");
	std::string other = text;
	other.replace(other.find(" 1\n"), 3, " 2\n");
	expect(!Reads(other, untouched), "rejects another format version");
	expect(untouched.appVersion == "before", "a rejected file changes nothing");

	const char* tmp = std::getenv("TEST_TMPDIR");
	const std::filesystem::path dir = tmp ? std::filesystem::path(tmp) : std::filesystem::temp_directory_path();
	const auto first = SaveRecording(dir, want), second = SaveRecording(dir, want);
	expect(!first.empty() && !second.empty() && first != second, "two saves in a row make two files");
	{
		std::ifstream in(first, std::ios::binary);
		std::string error;
		expect(ReadRecording(in, got, error) && Text(got) == text, "a saved file reads back");
	}
	std::error_code ec;
	std::filesystem::remove(first, ec);
	std::filesystem::remove(second, ec);
	expect(SaveRecording(dir / "does-not-exist", want).empty(), "an unwritable folder is reported");

	std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
