// SPDX-License-Identifier: AGPL-3.0-only

#include "LHSyncTab.h"
#include "Localization.h"
#include "Theme.h"

#include "app/control_client.h"
#include "app/pages/strings.h"
#include "core/util/strings.h"
#include "platform/clock.h"

#include <windows.h>
#include <shellapi.h>
#undef DrawText

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <functional>
#include <vector>

using namespace ui;
namespace pages = lhsync::pages;
using lhsync::Fmt;
using pages::Command;
using pages::Has;

namespace
{
	using Values = std::vector<std::pair<const char*, std::string>>;

	// LHSync's text in the selected language, its {placeholders} filled in.
	std::string T(const char* code, const Values& values = {})
	{
		std::string text = loc::tr(pages::Str(code));
		for (const auto& [name, value] : values)
		{
			const std::string key = "{" + std::string(name) + "}";
			for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + value.size()))
				text.replace(at, key.size(), value);
		}
		return text;
	}
	const std::string None = "-"; // LHSync's dash isn't in every font here
	std::string OrNone(const std::string& s) { return s.empty() ? None : s; }
	std::string Number(double v, int decimals, const char* code = nullptr, const char* name = "n")
	{
		if (!Has(v)) return None;
		const std::string number = Fmt("%.*f", decimals, v);
		return code ? T(code, { { name, number } }) : number;
	}
	std::string Duration(double seconds)
	{
		if (!Has(seconds) || seconds < 0) return None;
		const long n = (long)seconds;
		if (n < 60) return T("duration.s", { { "n", Fmt("%ld", n) } });
		if (n < 3600) return T("duration.min", { { "n", Fmt("%ld", n / 60) } });
		return T("duration.h", { { "h", Fmt("%ld", n / 3600) }, { "m", Fmt("%ld", n % 3600 / 60) } });
	}
	std::string Named(const char* prefix, const std::string& name)
	{
		const std::string code = prefix + name;
		return pages::HasStr(code) ? T(code.c_str()) : OrNone(name);
	}
	// The service's clock is this PC's, counted from its start.
	std::string TimeOfDay(double t)
	{
		// Fractions included, or it would change between two seconds as the two clocks tick.
		const double now = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
		const time_t at = (time_t)std::floor(now - std::max(0.0, lhsync::platform::MonotonicSeconds() - t));
		tm local{};
		localtime_s(&local, &at);
		return Fmt("%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
	}

	enum class Mark { Done, Working, Attention, Problem, Off };
	struct State { std::string code; Mark mark; };

	bool Warned(const pages::PageModel& m, const char* code)
	{
		const auto& warnings = m.status.warnings;
		return std::find(warnings.begin(), warnings.end(), code) != warnings.end();
	}
	bool OtherHeadset(const pages::PageModel& m) { return Warned(m, "other_headset"); }
	// Outlasts OtherHeadset. LHSync has another headset's alignment loaded, which Realign and Reset room would forget.
	bool OtherAlignment(const pages::PageModel& m) { return Warned(m, "other_alignment"); }
	State StateOf(const pages::PageModel& m)
	{
		const auto& s = m.status;
		std::string code = m.Live() ? s.state : "not_responding";
		if (code == "acquiring" && s.head == "still") code = "acquiring_still";
		if (code == "acquiring" && s.head == "frozen") code = "acquiring_frozen";
		// The driver pauses the search then, by telling LHSync there is no headset.
		if (m.Live() && OtherHeadset(m)) code = "searching";
		if (!pages::HasStr("state." + code + ".title")) code = "not_responding";
		const Mark mark = code == "aligned" ? Mark::Done
			: code == "searching" || code == "connecting" || code == "settling" || !code.rfind("acquiring", 0) ? Mark::Working
			: code == "no_cameras" || code == "no_stations" ? Mark::Attention
			: code == "part_error" || code == "not_responding" ? Mark::Problem : Mark::Off;
		return { code, mark };
	}
	std::string StateLine(const pages::PageModel& m, const std::string& code)
	{
		const auto& s = m.status;
		return T(("state." + code + ".line").c_str(), {
			{ "address", OrNone(s.headset_address) },
			{ "text", OrNone(s.error_text) },
			{ "host", "SteamVR" },
			{ "source", s.lighthouse_driver == "openhouse" ? "OpenHouse" : "SteamVR" },
			{ "n", code == "no_stations" ? Fmt("%d", std::max(0, s.stations_listed)) : Number(code == "acquiring_frozen" ? s.head_s : s.spots_per_s, 0) },
			{ "x", Number(s.median_deg, 2) } });
	}

	enum class Picture { Headset, Camera, Station, Alignment, Report };
	void Draw(ImDrawList* dl, Picture picture, ImVec2 c)
	{
		const ImU32 col = Col(P.textTitle);
		const float t = px(1.5f), r = px(2.5f);
		auto at = [&](float x, float y) { return ImVec2(c.x + px(x), c.y + px(y)); };
		switch (picture)
		{
		case Picture::Headset:
			dl->AddRect(at(-9, -5.5f), at(9, 5.5f), col, r, 0, t);
			dl->PathArcTo(at(0, 5.5f), px(3), 3.14159f, 6.28318f);
			dl->PathStroke(col, 0, t);
			break;
		case Picture::Camera:
			dl->AddRect(at(-9, -5), at(9, 7), col, r, 0, t);
			dl->AddLine(at(-3.5f, -7.5f), at(3.5f, -7.5f), col, t);
			dl->AddLine(at(-3.5f, -7.5f), at(-5, -5), col, t);
			dl->AddLine(at(3.5f, -7.5f), at(5, -5), col, t);
			dl->AddCircle(at(0, 1), px(3), col, 0, t);
			break;
		case Picture::Station:
			dl->AddRect(at(-7, -8), at(7, 8), col, r, 0, t);
			dl->AddCircle(c, px(3.2f), col, 0, t);
			break;
		case Picture::Alignment:
			dl->AddCircle(c, px(5.5f), col, 0, t);
			dl->AddLine(at(0, -9), at(0, -3.5f), col, t);
			dl->AddLine(at(0, 9), at(0, 3.5f), col, t);
			dl->AddLine(at(-9, 0), at(-3.5f, 0), col, t);
			dl->AddLine(at(9, 0), at(3.5f, 0), col, t);
			break;
		case Picture::Report:
			dl->AddRect(at(-6, -8), at(6, 8), col, r, 0, t);
			dl->AddLine(at(-3, -1), at(3, -1), col, t);
			dl->AddLine(at(-3, 3), at(3, 3), col, t);
			break;
		}
	}
	void Draw(ImDrawList* dl, Mark mark, ImVec2 c)
	{
		const float r = px(20), t = px(4);
		switch (mark)
		{
		case Mark::Done:
			dl->AddCircleFilled(c, r, Col(P.green), 48);
			DrawIcon(dl, Icon::Check, c, 22, Col(P.textOnAccent), 3);
			break;
		case Mark::Working:
		{
			ui::KeepDrawing();
			dl->AddCircle(c, r - t / 2, Col(P.borderButton), 48, t);
			const float from = std::fmod((float)ImGui::GetTime() * 4.0f, 6.28318f);
			dl->PathArcTo(c, r - t / 2, from, from + 1.6f, 24);
			dl->PathStroke(Col(P.yellow), 0, t);
			break;
		}
		case Mark::Attention:
		case Mark::Problem:
			dl->AddCircleFilled(c, r, Col(mark == Mark::Problem ? P.danger : P.yellow), 48);
			DrawTextCentered(dl, F.bold, 20, c, mark == Mark::Problem ? 0xffffff : P.textOnAccent, "!");
			break;
		case Mark::Off:
			dl->AddCircle(c, r - t / 2, Col(P.borderButton), 48, t);
			DrawIcon(dl, Icon::Minus, c, 18, Col(P.textMuted), 2.5f);
			break;
		}
	}
}

struct LHSyncTab::Impl
{
	pages::PageModel model;
	lhsync::ControlClient client;
	Page page = Page::Status;
	bool stationsOpen = true, inUse = false;
	bool editingHosts = false; // typed, not saved
	std::string hosts, hostsBefore;
	double hostsSent = -1; // when they were saved, until LHSync has them
	float width = 0;

	explicit Impl(const std::string& endpoint) : client({ endpoint }) { client.Start(); }

	void Send(Command::Kind kind, bool on = false) { Command c; c.kind = kind; c.on = on; client.Send(c); }
	void Set(const char* key, const std::string& json) { Command c; c.kind = Command::Set; c.key = key; c.value = json; client.Send(c); }

	// --- Cards ---

	static constexpr float Pad = 18, RowHeight = 52, Gap = 8;

	// A card at the cursor. Returns its top left; Close moves on past it.
	ImVec2 Card(float height)
	{
		const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + px(width), p.y + px(height));
		auto* dl = ImGui::GetWindowDrawList();
		dl->AddRectFilled(p, q, Col(P.cardActive), px(4));
		dl->AddRect(p, q, Col(P.borderStrong), px(4));
		return p;
	}
	void Close(ImVec2 p, float height)
	{
		ImGui::SetCursorScreenPos(p);
		ImGui::Dummy(ImVec2(px(width), px(height + Gap)));
	}
	static void Right(ImVec2 rightMiddle, unsigned color, const std::string& text)
	{
		const ImVec2 size = TextSize(F.regular, 13, text.c_str());
		DrawText(ImGui::GetWindowDrawList(), F.regular, 13, ImVec2(rightMiddle.x - size.x, rightMiddle.y - size.y / 2), color, text.c_str());
	}
	// Text of size 12, over several lines if it is wider than room. 0: always one line.
	static void Wrapped(ImVec2 p, unsigned color, const std::string& text, float room)
	{
		ImGui::GetWindowDrawList()->AddText(F.regular, px(12), p, Col(color), text.c_str(), nullptr, px(room));
	}
	// The left part of a row, with a description below if there is one.
	void Label(ImVec2 p, float height, const Picture* picture, const std::string& label, const std::string& description = "", float room = 0)
	{
		auto* dl = ImGui::GetWindowDrawList();
		if (picture) Draw(dl, *picture, ImVec2(p.x + px(Pad + 10), p.y + px(height / 2)));
		const float x = p.x + px(picture ? Pad + 36 : Pad), line = TextSize(F.medium, 13, "X").y;
		const float second = description.empty() ? 0 : TextSize(F.regular, 12, description.c_str(), room).y + px(2);
		const float y = p.y + (px(height) - line - second) / 2;
		DrawText(dl, F.medium, 13, ImVec2(x, y), P.textStrong, label.c_str());
		if (second) Wrapped(ImVec2(x, y + line + px(2)), P.textMuted, description, room);
	}
	void Row(Picture picture, const std::string& label, const std::string& value)
	{
		const ImVec2 p = Card(RowHeight);
		Label(p, RowHeight, &picture, label);
		Right(ImVec2(p.x + px(width - Pad), p.y + px(RowHeight / 2)), P.textButton, value);
		Close(p, RowHeight);
	}
	struct Action { std::string label; std::function<void()> run; };
	// In design pixels, with the gap before them.
	static float ButtonsWidth(const std::vector<Action>& actions)
	{
		float w = 0;
		for (const auto& a : actions) w += TextSize(F.medium, 13, a.label.c_str()).x / px(1) + 2 * ButtonOpts().padX + Gap;
		return w;
	}
	// Buttons that end at right, centred on middle. Returns where they start.
	static float Buttons(float right, float middle, const std::vector<Action>& actions, bool enabled = true)
	{
		ButtonOpts o;
		o.enabled = enabled;
		std::vector<float> widths;
		float x = right + px(Gap);
		for (const auto& a : actions) { widths.push_back(TextSize(F.medium, 13, a.label.c_str()).x + 2 * px(o.padX)); x -= widths.back() + px(Gap); }
		const float left = x, height = TextSize(F.medium, 13, "X").y + 2 * px(o.padY);
		for (size_t i = 0; i < actions.size(); ++i)
		{
			ImGui::SetCursorScreenPos(ImVec2(x, middle - height / 2));
			if (Button(actions[i].label.c_str(), o)) actions[i].run();
			x += widths[i] + px(Gap);
		}
		return left;
	}
	void ActionRow(const Picture* picture, const std::string& label, const std::string& description, const std::vector<Action>& actions, bool enabled = true)
	{
		const float room = width - 2 * Pad - (picture ? 36 : 0) - ButtonsWidth(actions) - Gap;
		const float height = std::max(62.0f, (TextSize(F.medium, 13, "X").y + TextSize(F.regular, 12, description.c_str(), room).y) / px(1) + 26);
		const ImVec2 p = Card(height);
		Label(p, height, picture, label, description, room);
		Buttons(p.x + px(width - Pad), p.y + px(height / 2), actions, enabled);
		Close(p, height);
	}
	void Bar(const std::string& text, const std::vector<Action>& actions = {})
	{
		const float right = actions.empty() ? 0.0f : 130.0f, inner = width - 2 * Pad - right;
		const float lines = TextSize(F.regular, 13, text.c_str(), inner).y / px(1), height = std::max(actions.empty() ? 0.0f : RowHeight, lines + 24);
		const ImVec2 p = Card(height);
		ImGui::SetCursorScreenPos(ImVec2(p.x + px(Pad), p.y + px((height - lines) / 2)));
		TextWrapped(F.regular, 13, P.yellow, inner, text.c_str());
		if (!actions.empty()) Buttons(p.x + px(width - Pad), p.y + px(height / 2), actions, model.Live());
		Close(p, height);
	}

	// --- Pages ---

	void StatusPage()
	{
		const auto& s = model.status;
		const State state = StateOf(model);
		const bool live = model.Live(), paused = s.state == "paused" || s.paused;
		const bool ours = live && !OtherAlignment(model);
		{
			const ImVec2 p = ImGui::GetCursorScreenPos();
			Draw(ImGui::GetWindowDrawList(), state.mark, ImVec2(p.x + px(22), p.y + px(24)));
			const float left = Buttons(p.x + px(width), p.y + px(24), {
				{ T("button.realign"), [&] { Send(Command::Realign); } } }, ours && (paused || state.mark != Mark::Off));
			ImGui::SetCursorScreenPos(p);
			const float pause = Buttons(left - px(Gap), p.y + px(24), {
				{ T(paused ? "button.resume" : "button.pause"), [&] { Send(Command::Pause, !paused); } } }, ours && (paused || s.has_alignment));
			ImGui::SetCursorScreenPos(ImVec2(p.x + px(60), p.y));
			Text(F.semibold, 19, state.mark == Mark::Done ? P.textBright : state.mark == Mark::Off ? P.textMuted : P.yellow, T(("state." + state.code + ".title").c_str()).c_str());
			ImGui::SetCursorScreenPos(ImVec2(p.x + px(60), p.y + px(27)));
			TextWrapped(F.regular, 13, P.textButton, (pause - p.x) / px(1) - 76, StateLine(model, state.code).c_str());
			const float used = std::max(48.0f, (ImGui::GetCursorScreenPos().y - p.y) / px(1));
			ImGui::SetCursorScreenPos(p);
			ImGui::Dummy(ImVec2(px(width), px(used + 20)));
		}
		for (const auto& code : s.warnings)
		{
			if (code == "part_old")
			{
				if (OtherAlignment(model)) continue; // not the one to update
				std::vector<Action> update;
				if (s.part_updatable) update.push_back({ T("warning.part_old.button"), [&] { Send(Command::UpdateHeadset); } });
				Bar(T("warning.part_old.text", { { "a", OrNone(s.part_version) }, { "b", OrNone(s.part_ships) } }), update);
			}
			else if (code == "other_headset") Bar(loc::tr("The cameras that answered are on another headset, so they aren't used. Put that headset to sleep, or start LHSync on the one you're wearing."));
			else if (code == "no_part" || code == "level_none") Bar(T(("warning." + code + ".text").c_str()));
		}
		// Not only with part_old, which goes away while the headset part restarts.
		if (!s.part_update.empty()) Bar(s.part_update);
		Row(Picture::Headset, T("row.headset"), s.headset_model.empty() && s.headset_address.empty() ? None
			: T("value.headset", { { "model", OrNone(s.headset_model) }, { "address", OrNone(s.headset_address) } }));
		Row(Picture::Camera, T("row.cameras"), Number(s.camera_fps, 0, "value.camera_fps"));
		Stations();
		Row(Picture::Alignment, T("row.alignment"), !Has(s.since_s) || OtherAlignment(model) ? None
			: T(s.has_alignment ? "value.aligned_for" : "value.searching_for", { { "t", Duration(s.since_s) } }));
		using Report = pages::PageModel::Report;
		const Picture report = Picture::Report;
		ActionRow(&report, T("row.report"), model.report == Report::Saved ? T("row.report.saved", { { "file", model.report_file } })
			: T(model.report == Report::Failed ? "row.report.failed" : "row.report.description"),
			{ { T("button.save_report"), [&] { Send(Command::SaveReport); } } }, live);
	}

	void Stations()
	{
		const auto& s = model.status;
		const float line = 38;
		const int count = (int)s.stations.size(), seenNow = (int)std::count_if(s.stations.begin(), s.stations.end(), [](const auto& st) { return Has(st.seen_s); });
		const float height = RowHeight + (stationsOpen ? line * count : 0);
		const ImVec2 p = Card(height);
		const Picture picture = Picture::Station;
		Label(p, RowHeight, &picture, T("row.stations"));
		Right(ImVec2(p.x + px(width - Pad - (count ? 26 : 0)), p.y + px(RowHeight / 2)), P.textButton, s.has_alignment
			? T("value.stations_seen", { { "a", Fmt("%d", seenNow) }, { "b", Fmt("%d", count) } }) : T("value.stations_listed", { { "b", Fmt("%d", count) } }));
		auto* dl = ImGui::GetWindowDrawList();
		if (count)
		{
			const ImVec2 c(p.x + px(width - Pad - 6), p.y + px(RowHeight / 2));
			const float w = px(5), h = px(stationsOpen ? -2.5f : 2.5f);
			dl->AddLine(ImVec2(c.x - w, c.y - h), ImVec2(c.x, c.y + h), Col(P.textTitle), px(1.6f));
			dl->AddLine(ImVec2(c.x, c.y + h), ImVec2(c.x + w, c.y - h), Col(P.textTitle), px(1.6f));
			ImGui::SetCursorScreenPos(p);
			ImGui::InvisibleButton("##stations", ImVec2(px(width), px(RowHeight)));
			HoverHand();
			if (ImGui::IsItemClicked()) stationsOpen = !stationsOpen;
		}
		for (int i = 0; height > RowHeight && i < count; ++i)
		{
			const auto& st = s.stations[i];
			const float top = p.y + px(RowHeight + line * i), y = top + (px(line) - TextSize(F.regular, 13, "X").y) / 2;
			dl->AddRectFilled(ImVec2(p.x + 1, top), ImVec2(p.x + px(width) - 1, top + 1), Col(P.borderStrong));
			auto column = [&](float at, unsigned color, const std::string& text) { DrawText(dl, F.regular, 13, ImVec2(p.x + px(at * width), y), color, text.c_str()); };
			const std::string generation = st.generation == 1 ? "1.0" : st.generation == 2 ? "2.0" : None;
			column(54 / 900.0f, P.textStrong, OrNone(st.serial));
			column(0.29f, P.textButton, st.channel ? T("station.generation", { { "g", generation }, { "c", Fmt("%d", st.channel) } }) : generation);
			column(0.49f, Has(st.seen_s) ? P.textButton : P.textMuted, !Has(st.seen_s) ? T("station.not_seen")
				: st.seen_s < 1 ? T("station.seen_now") : T("station.seen_ago", { { "t", Duration(st.seen_s) } }));
			if (Has(st.seen_s)) column(0.69f, P.textButton, Number(st.support, 0, "station.sightings"));
			if (Has(st.distance_m)) Right(ImVec2(p.x + px(width - Pad), top + px(line / 2)), P.textButton, Number(st.distance_m, 1, "station.distance", "d"));
		}
		Close(p, height);
	}

	using Rows = std::vector<std::pair<const char*, std::string>>;
	void Group(const char* title, const Rows& rows)
	{
		const float head = 42, line = 30, height = head + line * rows.size() + 6;
		const ImVec2 p = Card(height);
		Label(p, head, nullptr, T(title));
		auto* dl = ImGui::GetWindowDrawList();
		dl->AddRectFilled(ImVec2(p.x + 1, p.y + px(head)), ImVec2(p.x + px(width) - 1, p.y + px(head) + 1), Col(P.borderStrong));
		for (size_t i = 0; i < rows.size(); ++i)
		{
			const float middle = p.y + px(head + 3 + line * (i + 0.5f));
			const std::string label = T(rows[i].first);
			DrawText(dl, F.regular, 13, ImVec2(p.x + px(Pad), middle - TextSize(F.regular, 13, "X").y / 2), P.text, label.c_str());
			Right(ImVec2(p.x + px(width - Pad), middle), P.textButton, rows[i].second);
		}
		Close(p, height);
	}

	void DetailsPage()
	{
		const auto& s = model.status;
		const float full = width;
		const ImVec2 top = ImGui::GetCursorScreenPos();
		width = (full - Gap) / 2;
		ImGui::BeginGroup();
		Group("details.headset", { { "details.model", OrNone(s.headset_model) }, { "details.id", OrNone(s.headset_id) },
			{ "details.address", OrNone(s.headset_address) }, { "details.firmware", OrNone(s.firmware) }, { "details.part", OrNone(s.part_version) },
			{ "details.streamer", OrNone(s.streamer) }, { "details.cameras_used", s.cameras_used < 0 ? None : Fmt("%d", s.cameras_used) } });
		Group("details.lighthouse", { { "details.station_source", s.lighthouse_driver.empty() ? None : s.lighthouse_driver == "openhouse" ? "OpenHouse" : "SteamVR" },
			{ "details.devices_moved", s.tracked_devices < 0 ? None : Fmt("%d", s.tracked_devices) } });
		ImGui::EndGroup();
		float bottom = ImGui::GetCursorScreenPos().y;
		ImGui::SetCursorScreenPos(ImVec2(top.x + px(width + Gap), top.y));
		ImGui::BeginGroup();
		Group("details.alignment", { { "details.yaw", Number(s.yaw_deg, 1, "value.deg") },
			{ "details.offset", s.t_m.size() < 3 ? None : T("value.offset", { { "x", Number(s.t_m[0], 2) }, { "y", Number(s.t_m[1], 2) }, { "z", Number(s.t_m[2], 2) } }) },
			{ "details.median_error", Number(s.median_deg, 2, "value.deg") }, { "details.sightings", Number(s.sightings, 0) },
			{ "details.settling", Number(s.settling_cm, 1, "value.cm") } });
		Group("details.timing", { { "details.pose_delay", Number(s.pose_delay_ms, 1, s.delay_learned ? "value.learned" : "value.not_learned", "ms") },
			{ "details.round_trip", Number(s.rtt_ms, 1, "value.ms") }, { "details.spots", Number(s.spots_per_s, 0, "value.per_s") },
			{ "details.sightings_per_s", Number(s.sightings_per_s, 0, "value.per_s") } });
		Group("details.level", { { "details.level_source", Named("level.", s.level_source) }, { "details.tilt", Number(s.tilt_deg, 2, "value.deg") },
			{ "details.spread", Number(s.level_sd_deg, 2, "value.deg") } });
		ImGui::EndGroup();
		bottom = std::max(bottom, ImGui::GetCursorScreenPos().y);
		width = full;
		ImGui::SetCursorScreenPos(ImVec2(top.x, bottom));

		// Newest first.
		const float head = 42, line = 24, height = head + line * std::max<size_t>(1, model.events.size()) + 14;
		const ImVec2 p = Card(height);
		Label(p, head, nullptr, T("details.events"));
		auto* dl = ImGui::GetWindowDrawList();
		dl->AddRectFilled(ImVec2(p.x + 1, p.y + px(head)), ImVec2(p.x + px(width) - 1, p.y + px(head) + 1), Col(P.borderStrong));
		dl->PushClipRect(p, ImVec2(p.x + px(width - Pad), p.y + px(height)), true);
		float y = p.y + px(head + 8);
		if (model.events.empty()) DrawText(dl, F.regular, 13, ImVec2(p.x + px(Pad), y), P.textMuted, "No recent messages.");
		for (auto e = model.events.rbegin(); e != model.events.rend(); ++e, y += px(line))
		{
			DrawText(dl, F.mono, 11.5f, ImVec2(p.x + px(Pad), y), P.textMuted, TimeOfDay(e->t).c_str());
			DrawText(dl, F.mono, 11.5f, ImVec2(p.x + px(Pad + 80), y), P.text, (e->text.empty() ? e->code : e->text).c_str());
		}
		dl->PopClipRect();
		Close(p, height);

		const std::filesystem::path folder = std::u8string(model.data_dir.begin(), model.data_dir.end());
		auto open = [](const std::filesystem::path& what) { ShellExecuteW(nullptr, L"open", what.c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
		ActionRow(nullptr, T("details.files"), loc::tr("The log, recordings and reports"), {
			{ T("button.open_data_folder"), [&] { open(folder); } }, { T("button.open_log"), [&] { open(folder / "lhsync.log"); } } }, !model.data_dir.empty());
	}

	void SettingsPage()
	{
		const auto& s = model.status;
		const bool live = model.Live();
		auto toggle = [&](const char* key, const char* hint) {
			bool on = model.Setting(key, false);
			if (CheckboxRow(T((std::string("setting.") + key).c_str()).c_str(), hint, &on, width, live)) Set(key, on ? "true" : "false");
			return on;
		};
		const bool recorded = model.Setting("record_sessions", false);
		toggle("level_with_imu", "Keeps the floor level even with only two base stations.");
		// The setting only starts recordings, so switching it off has to end the one that is running.
		if (!toggle("record_sessions", "Saves what the cameras report, for bug reports. Recordings stay on this PC.") && recorded) Send(Command::Record, false);

		// The chosen headset stays listed while it doesn't answer.
		std::vector<std::string> ids{ "auto" }, names{ T("setting.headset.auto") };
		for (const auto& c : s.candidates)
		{
			if (c.id.empty()) continue; // an address that hasn't answered
			ids.push_back(c.id);
			names.push_back(T("setting.headset.candidate", { { "model", OrNone(c.model) }, { "id", c.id } }));
		}
		if (!s.headset_choice.empty() && std::find(ids.begin(), ids.end(), s.headset_choice) == ids.end())
		{
			ids.push_back(s.headset_choice);
			names.push_back(s.headset_choice);
		}
		int chosen = s.headset_choice.empty() ? 0 : (int)(std::find(ids.begin(), ids.end(), s.headset_choice) - ids.begin());
		std::vector<const char*> items;
		for (const auto& name : names) items.push_back(name.c_str());
		if (DropdownRow(T("setting.headset").c_str(), "Automatic picks the headset SteamVR is using.", &chosen, items.data(), (int)items.size(), width, 250) && live)
		{
			Command c;
			c.kind = Command::ChooseHeadset;
			c.id = ids[chosen];
			client.Send(c);
		}

		Hosts(live);

		const std::string reset = T("button.reset_room");
		SettingRow(T("setting.room"), T("dialog.reset_room.text"), ButtonsWidth({ { reset, {} } }), [&](float right, float middle) {
			Buttons(right, middle, { { reset, [&] { ImGui::OpenPopup("###ResetRoom"); } } }, live && !OtherAlignment(model));
		});
		ImGui::SetNextWindowSize(ImVec2(px(460), 0), ImGuiCond_Always);
		if (ImGui::BeginPopupModal("###ResetRoom", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar))
		{
			Text(F.semibold, 18, P.textStrong, T("dialog.reset_room.title").c_str());
			VSpace(12);
			TextWrapped(F.regular, 13, P.text, 430, T("dialog.reset_room.text").c_str());
			VSpace(16);
			ButtonOpts danger;
			danger.kind = ButtonKind::Danger;
			danger.enabled = live && !OtherAlignment(model);
			if (Button(reset.c_str(), danger)) { Send(Command::ResetRoom); ImGui::CloseCurrentPopup(); }
			ImGui::SameLine(0, px(Gap));
			if (Button(T("button.cancel").c_str())) ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}
	}

	// Like the widgets' rows in Theme.cpp, with something else on the right.
	template<class Control> void SettingRow(const std::string& label, const std::string& hint, float controlWidth, Control control)
	{
		const float room = width - controlWidth - Gap;
		const float height = std::max(62.0f, 25 + (TextSize(F.regular, 13, "X").y + TextSize(F.regular, 12, hint.c_str(), room).y) / px(1));
		const ImVec2 p = ImGui::GetCursorScreenPos();
		auto* dl = ImGui::GetWindowDrawList();
		const float line = TextSize(F.regular, 13, "X").y;
		DrawText(dl, F.regular, 13, ImVec2(p.x, p.y + px(11)), P.text, label.c_str());
		Wrapped(ImVec2(p.x, p.y + px(14) + line), P.textDim, hint, room);
		control(p.x + px(width), p.y + px(height / 2));
		ImGui::SetCursorScreenPos(p);
		ImGui::Dummy(ImVec2(px(width), px(height)));
		dl->AddRectFilled(ImVec2(p.x, p.y + px(height) - 1), ImVec2(p.x + px(width), p.y + px(height)), Col(P.rowRule));
	}

	void Hosts(bool live)
	{
		std::string saved;
		if (const auto* list = model.status.settings.get("hosts"))
			for (const auto& host : list->a) saved += (saved.empty() ? "" : ", ") + host.s;
		// After saving, what was typed stays until LHSync has it. If that takes too long it can be saved again.
		if (hostsSent >= 0 && saved != hostsBefore) hostsSent = -1;
		if (hostsSent >= 0 && lhsync::platform::MonotonicSeconds() - hostsSent > 3)
		{
			hostsSent = -1;
			editingHosts = true;
		}
		if (!editingHosts && hostsSent < 0) hosts = saved;
		const std::vector<Action> button{ { T("button.save"), {} } };
		SettingRow(T("setting.headset.address"), loc::tr("Only needed when the headset isn't found on its own."), 200 + Gap + ButtonsWidth(button), [&](float right, float middle) {
			auto save = [&] {
				lhsync::JsonWriter w;
				w.BeginArray();
				std::string text = hosts, list;
				std::replace_if(text.begin(), text.end(), [](char c) { return c == ',' || c == ';' || c == '\t'; }, ' ');
				for (const auto& host : lhsync::Split(text, ' '))
					if (!host.empty()) { w.Str(host); list += (list.empty() ? "" : ", ") + host; }
				w.EndArray();
				Set("hosts", w.str());
				editingHosts = false;
				hostsBefore = saved;
				hostsSent = list == saved ? -1 : lhsync::platform::MonotonicSeconds();
			};
			const float left = Buttons(right, middle, { { T("button.save"), save } }, live && editingHosts) - px(Gap + 200);
			PushFont(F.regular, 13);
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(10), px(9)));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, px(4));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
			ImGui::SetCursorScreenPos(ImVec2(left, middle - ImGui::GetFrameHeight() / 2));
			ImGui::SetNextItemWidth(px(200));
			const auto grow = [](ImGuiInputTextCallbackData* data) {
				auto& text = *static_cast<std::string*>(data->UserData);
				text.resize(data->BufTextLen);
				data->Buf = text.data();
				return 0;
			};
			if (ImGui::InputTextWithHint("##hosts", pages::Str("setting.headset.address.placeholder"), hosts.data(), hosts.capacity() + 1,
				ImGuiInputTextFlags_CallbackResize, grow, &hosts))
			{
				editingHosts = true;
				hostsSent = -1;
			}
			ImGui::PopStyleVar(3);
			PopFont();
		});
	}
};

LHSyncTab::LHSyncTab(const std::string& endpoint) : impl_(std::make_unique<Impl>(endpoint)) { }
LHSyncTab::~LHSyncTab() = default;

void LHSyncTab::Poll(bool driverConnected)
{
	impl_->client.Poll(impl_->model);
	impl_->inUse = impl_->model.Live() || (impl_->inUse && driverConnected);
}
bool LHSyncTab::InUse() const { return impl_->inUse; }
void LHSyncTab::Show(Page page) { impl_->page = page; }

void LHSyncTab::Render(float width, bool notApplied)
{
	auto& m = *impl_;
	m.width = width;
	ImGui::PushID("lhsync");
	const ImVec2 top = ImGui::GetCursorScreenPos();
	const std::pair<Page, const char*> all[] = { { Page::Status, "tab.status" }, { Page::Details, "tab.details" }, { Page::Settings, "tab.settings" } };
	for (const auto& [page, code] : all)
	{
		if (Pill(T(code).c_str(), m.page == page, F.semibold, 12.5f)) m.page = page;
		ImGui::SameLine(0, px(6));
	}
	const std::string version = "LHSync " + m.model.service_version;
	Impl::Right(ImVec2(top.x + px(width), top.y + px(13)), P.textDim, version);
	ImGui::NewLine();
	VSpace(20);
	if (notApplied)
	{
		Hint("Lighthouse calibration is selected; camera corrections are not applied.", width);
		VSpace(12);
	}
	switch (m.page)
	{
	case Page::Status: m.StatusPage(); break;
	case Page::Details: m.DetailsPage(); break;
	case Page::Settings: m.SettingsPage(); break;
	}
	ImGui::PopID();
}
