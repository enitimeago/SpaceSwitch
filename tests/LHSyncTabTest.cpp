// SPDX-License-Identifier: AGPL-3.0-only
// The LHSync Camera tab against a fake service: what its buttons send, when it is in use, and that its texts are
// translated. Its pages are drawn without a GPU; LHSYNC_TAB_PICTURES or the first argument names a folder to save them in.
#include "LHSyncTab.h"
#include "Localization.h"
#include "Theme.h"
#include "app/pages/strings.h"
#include "platform/clock.h"
#include "platform/endpoint.h"
#include <windows.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { std::printf("FAIL %s\n", what.c_str()); ++failures; } }

static const char* Hello = R"({"type":"hello","host":"spaceswitch","version":"2.0.1","data_dir":"C:\\Temp\\LHSync"})";
static const char* Aligned = R"({"type":"status","t":21.5,"state":"aligned","warnings":[],"hmd":{"streamer":"vrlink"},
"headset":{"model":"Steam Frame","id":"1a2b3c4d","address":"192.168.1.50","firmware":"SteamOS 20261201","part":"2.0.1","candidates":[{"model":"","id":"","address":"192.168.1.77"},{"model":"Steam Frame","id":"1a2b3c4d","address":"192.168.1.50"}]},
"link":{"state":"connected","rtt_ms":3.2,"cameras_used":2,"camera_fps":67,"spots_per_s":104,"sightings_per_s":38,"head":"moving"},
"lighthouse":{"driver":"spaceswitch","settled":true,"stations_listed":2,"tracked_devices":5},
"stations":[{"serial":"LHB-1A2B3C4D","generation":2,"channel":1,"support":432,"seen_s":0.4,"distance_m":3.34},
{"serial":"LHB-5E6F7A8B","generation":2,"channel":2,"support":337,"seen_s":6.2,"distance_m":2.48}],
"alignment":{"has":true,"locked":true,"paused":false,"yaw_deg":-51.5,"t":[-0.66,0.65,1.08],"median_deg":0.14,"sightings":769,"since_s":781,"settling_cm":0},
"timing":{"pose_delay_ms":4.9,"learned":true},"level":{"source":"imu","tilt_deg":0.71,"sd_deg":0.27},
"settings":{"version":1,"enabled":true,"hosts":["192.168.1.50"],"level_with_imu":true,"hide_unplaced":true,"record_sessions":false}})";
static const char* Finding = R"({"type":"status","t":22,"state":"acquiring","warnings":["part_old","level_none"],
"headset":{"model":"Steam Frame","id":"1a2b3c4d","address":"192.168.1.50","part":"2.0.0","ships":"2.0.1","updatable":true},
"link":{"camera_fps":67,"spots_per_s":74,"head":"moving"},"lighthouse":{"stations_listed":2},
"stations":[{"serial":"LHB-1A2B3C4D","generation":2,"channel":1,"seen_s":-1},{"serial":"LHB-5E6F7A8B","generation":2,"channel":2,"seen_s":-1}],
"alignment":{"has":false,"since_s":48,"median_deg":-1},"settings":{"hosts":[]}})";

struct Service : lhsync::platform::EndpointServer::Handler
{
	lhsync::platform::EndpointServer server;
	std::mutex mutex;
	std::vector<std::string> lines;
	void OnConnect(lhsync::platform::EndpointServer::ClientId id) override { server.Send(id, Hello); }
	void OnLine(lhsync::platform::EndpointServer::ClientId, const std::string& line) override { std::lock_guard l(mutex); lines.push_back(line); }
	// The pipe takes one message per line.
	void Send(std::string json) { json.erase(std::remove(json.begin(), json.end(), '\n'), json.end()); server.Broadcast(json); }
	bool Got(const std::string& part)
	{
		std::lock_guard l(mutex);
		return std::any_of(lines.begin(), lines.end(), [&](const auto& line) { return line.find(part) != std::string::npos; });
	}
};

static void UpdateTextures()
{
	for (ImTextureData* t : ImGui::GetPlatformIO().Textures)
	{
		if (t->Status == ImTextureStatus_WantCreate || t->Status == ImTextureStatus_WantUpdates)
		{
			t->SetTexID((ImTextureID)(intptr_t)t);
			t->SetStatus(ImTextureStatus_OK);
		}
		else if (t->Status == ImTextureStatus_WantDestroy)
		{
			t->SetTexID(ImTextureID_Invalid);
			t->SetStatus(ImTextureStatus_Destroyed);
		}
	}
}

// Draws the frame into a BMP.
static void Save(const std::string& path)
{
	const ImDrawData* data = ImGui::GetDrawData();
	const int W = (int)data->DisplaySize.x, H = (int)data->DisplaySize.y;
	std::vector<float> image(W * H * 3);
	for (const ImDrawList* list : data->CmdLists)
		for (const ImDrawCmd& cmd : list->CmdBuffer)
		{
			const auto* t = (const ImTextureData*)(intptr_t)cmd.GetTexID();
			for (unsigned i = 0; i < cmd.ElemCount; i += 3)
			{
				const ImDrawVert* v[3];
				for (int k = 0; k < 3; ++k) v[k] = &list->VtxBuffer[cmd.VtxOffset + list->IdxBuffer[cmd.IdxOffset + i + k]];
				const auto edge = [](ImVec2 a, ImVec2 b, float x, float y) { return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x); };
				const float area = edge(v[0]->pos, v[1]->pos, v[2]->pos.x, v[2]->pos.y);
				if (area == 0) continue;
				const auto [x0, x1] = std::minmax({ v[0]->pos.x, v[1]->pos.x, v[2]->pos.x });
				const auto [y0, y1] = std::minmax({ v[0]->pos.y, v[1]->pos.y, v[2]->pos.y });
				for (int y = (int)std::max({ y0, cmd.ClipRect.y, 0.0f }); y < std::min({ y1 + 1, cmd.ClipRect.w, (float)H }); ++y)
					for (int x = (int)std::max({ x0, cmd.ClipRect.x, 0.0f }); x < std::min({ x1 + 1, cmd.ClipRect.z, (float)W }); ++x)
					{
						float w[3], c[4] = {}, u = 0, s = 0;
						bool inside = true;
						for (int k = 0; k < 3; ++k)
						{
							const ImVec2 a = v[(k + 1) % 3]->pos, b = v[(k + 2) % 3]->pos;
							w[k] = edge(a, b, x + 0.5f, y + 0.5f) / area;
							// A shared edge belongs to one of its two triangles.
							const float dx = (b.x - a.x) * (area > 0 ? 1 : -1), dy = (b.y - a.y) * (area > 0 ? 1 : -1);
							inside = inside && (w[k] > 0 || (w[k] == 0 && (dy < 0 || (dy == 0 && dx > 0))));
						}
						if (!inside) continue;
						for (int k = 0; k < 3; ++k)
						{
							for (int j = 0; j < 4; ++j) c[j] += w[k] * ((v[k]->col >> (8 * j)) & 255) / 255.0f;
							u += w[k] * v[k]->uv.x;
							s += w[k] * v[k]->uv.y;
						}
						const auto* texel = (const unsigned char*)const_cast<ImTextureData*>(t)->GetPixelsAt(
							std::clamp((int)(u * t->Width), 0, t->Width - 1), std::clamp((int)(s * t->Height), 0, t->Height - 1));
						const float alpha = c[3] * texel[t->BytesPerPixel - 1] / 255.0f;
						for (int j = 0; j < 3; ++j) { float& p = image[(y * W + x) * 3 + j]; p += (c[j] - p) * alpha; }
					}
			}
		}
	const int stride = (W * 3 + 3) / 4 * 4;
	std::vector<unsigned char> rows(stride * H);
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x)
			for (int j = 0; j < 3; ++j) rows[(H - 1 - y) * stride + x * 3 + j] = (unsigned char)std::lround(image[(y * W + x) * 3 + 2 - j] * 255);
	BITMAPFILEHEADER file{ 0x4D42, (DWORD)(54 + rows.size()), 0, 0, 54 };
	BITMAPINFOHEADER info{ sizeof info, W, H, 1, 24 };
	if (FILE* f = std::fopen(path.c_str(), "wb"))
	{
		std::fwrite(&file, sizeof file, 1, f);
		std::fwrite(&info, sizeof info, 1, f);
		std::fwrite(rows.data(), 1, rows.size(), f);
		std::fclose(f);
	}
}

int main(int argc, char** argv)
{
	char folder[512] = "";
	GetEnvironmentVariableA("LHSYNC_TAB_PICTURES", folder, sizeof folder);
	const std::string pictures = argc > 1 ? argv[1] : folder;

	// Every text the tab uses, and Korean too, which other tabs lack in part.
	for (const auto& entry : lhsync::pages::kStrings)
	{
		const std::string code = entry.code, text = entry.text;
		static const char* const unused[] = { "state.host_off", "state.driver_off", "state.disabled", "details.host", "details.tap", "details.pose_updates",
			"details.poses_", "details.ns_per_call", "details.offset_writes", "details.controller", "value.installed", "value.not_installed", "value.events_count" };
		const auto starts = [&](const char* prefix) { return !code.rfind(prefix, 0); };
		if (std::none_of(std::begin(unused), std::end(unused), starts) &&
			(starts("state.") || starts("row.") || starts("value.") || starts("station.") || starts("duration.") || starts("details.") || starts("level.")))
		{
			// Nothing to translate: Lighthouse, {n} ms, {x}, {y}, {z} m.
			std::string words;
			int depth = 0;
			for (char c : text) { depth += c == '{'; if (!depth && std::isalpha((unsigned char)c)) words += c; depth -= c == '}'; }
			if (words.size() < 3 && code != "details.id" && !starts("duration.")) continue;
			if (words == "Lighthouse") continue;
			for (auto lang : { loc::Lang::Japanese, loc::Lang::Chinese, loc::Lang::Korean })
			{
				loc::SetLanguage(lang);
				check(loc::tr(entry.text) != std::string(entry.text) || code == "details.id", "translated: " + code);
			}
		}
	}
	for (auto lang : { loc::Lang::Japanese, loc::Lang::Chinese, loc::Lang::Korean })
	{
		loc::SetLanguage(lang);
		const std::string other = "The cameras that answered are on another headset, so they aren't used. Put that headset to sleep, or start LHSync on the one you're wearing.";
		check(loc::tr(other.c_str()) != other, "translated: other_headset");
	}
	loc::SetLanguage(loc::Lang::English);

	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	io.DisplaySize = ImVec2(948, 1040);
	io.DeltaTime = 1 / 60.0f;
	ui::Init(1, false);

	const std::string pipe = "SpaceSwitchTabTest-" + std::to_string(GetCurrentProcessId());
	Service service;
	bool driver = true;
	float width = 900;
	LHSyncTab tab(pipe);
	auto frame = [&](bool notApplied = false) {
		tab.Poll(driver);
		ImGui::NewFrame();
		ImGui::SetNextWindowPos(ImVec2(0, 0));
		ImGui::SetNextWindowSize(io.DisplaySize);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 24));
		ImGui::Begin("page", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
		ImGui::PopStyleVar();
		tab.Render(width, notApplied);
		ImGui::End();
		ImGui::Render();
		UpdateTextures();
	};
	auto until = [&](const std::function<bool()>& done, double seconds = 10) {
		for (const double end = lhsync::platform::MonotonicSeconds() + seconds; lhsync::platform::MonotonicSeconds() < end; lhsync::platform::SleepMs(5))
		{
			frame();
			if (done()) return true;
		}
		return false;
	};
	auto picture = [&](const char* name) { frame(); frame(); if (!pictures.empty()) Save(pictures + "/" + name + ".bmp"); };
	// Moves the mouse over the page until it is on the item, then clicks. False if the page has no such item.
	auto click = [&](std::initializer_list<const char*> ids, const char* window = "page") {
		auto id = [&] {
			const ImGuiWindow* w = ImGui::FindWindowByName(window);
			ImGuiID result = w ? w->ID : 0;
			for (const char* part : ids) result = ImHashStr(part, 0, result);
			return result;
		}();
		for (float y = 4; y < io.DisplaySize.y; y += 8)
			for (float x = 4; x < io.DisplaySize.x; x += 12)
			{
				io.AddMousePosEvent(x, y);
				frame();
				if (ImGui::GetCurrentContext()->HoveredId != id) continue;
				io.AddMouseButtonEvent(0, true);
				frame();
				io.AddMouseButtonEvent(0, false);
				frame();
				io.AddMousePosEvent(-1, -1);
				frame();
				return true;
			}
		return false;
	};
	auto sends = [&](std::initializer_list<const char*> ids, const char* command) {
		check(click(ids), std::string("there is a control for ") + command);
		check(until([&] { return service.Got(command); }, 3), std::string("it sends ") + command);
	};

	frame();
	check(!tab.InUse(), "not in use without a service");
	check(service.server.Start(pipe, &service), "the fake service starts");
	check(until([&] { return service.server.client_count() > 0; }), "the tab connects");
	lhsync::platform::SleepMs(100);
	service.Send(Aligned);
	check(until([&] { return tab.InUse(); }), "in use once the service has sent a status");

	picture("status");
	sends({ "lhsync", "Realign" }, R"("cmd":"realign")");
	sends({ "lhsync", "Pause" }, R"("cmd":"pause","on":true)");
	sends({ "lhsync", "Save report" }, R"("cmd":"save_report")");
	service.Send(R"({"type":"event","t":5,"code":"report.saved","text":"report.saved path=reports/r.zip","fields":{"path":"reports/r.zip"}})");
	service.Send(R"({"type":"event","t":21,"code":"identity.ok","text":"identity.ok stations=2"})");
	tab.Show(LHSyncTab::Page::Details);
	until([] { return false; }, 0.3);
	picture("details");

	tab.Show(LHSyncTab::Page::Settings);
	service.Send(Aligned);
	until([] { return false; }, 0.3);
	picture("settings");
	width = 492; // the page at UI scale 2
	picture("settings-narrow");
	tab.Show(LHSyncTab::Page::Status);
	picture("status-narrow");
	tab.Show(LHSyncTab::Page::Settings);
	width = 900;
	sends({ "lhsync", "Level with tracker accelerometers", "##row" }, R"("cmd":"set","key":"level_with_imu","value":false)");
	sends({ "lhsync", "Record every session", "##row" }, R"("cmd":"set","key":"record_sessions","value":true)");
	check(!service.Got(R"("cmd":"record")"), "which starts recordings by itself");
	std::string recording = Aligned;
	recording.replace(recording.find(R"("record_sessions":false)"), 23, R"("record_sessions":true)");
	service.Send(recording);
	until([] { return false; }, 0.3);
	sends({ "lhsync", "Record every session", "##row" }, R"("cmd":"set","key":"record_sessions","value":false)");
	check(until([&] { return service.Got(R"("cmd":"record","on":false)"); }, 3), "and ends the running recording when switched off");
	service.Send(Aligned);
	until([] { return false; }, 0.3);
	check(click({ "lhsync", "##hosts" }), "there is an address box");
	io.AddKeyEvent(ImGuiKey_End, true);
	frame();
	io.AddKeyEvent(ImGuiKey_End, false);
	io.AddInputCharactersUTF8(", 192.168.1.51");
	frame();
	frame();
	// A new status mustn't undo what is being typed.
	service.Send(Aligned);
	until([] { return false; }, 0.3);
	sends({ "lhsync", "Save" }, R"("cmd":"set","key":"hosts","value":["192.168.1.50","192.168.1.51"])");
	// LHSync hasn't taken it: what was typed can be sent again, with more than fits a small buffer.
	service.Send(Aligned);
	until([] { return false; }, 3.3);
	check(click({ "lhsync", "##hosts" }), "the address box is still there");
	io.AddKeyEvent(ImGuiKey_End, true);
	frame();
	io.AddKeyEvent(ImGuiKey_End, false);
	std::string many, sent;
	for (int i = 100; i < 140; ++i) { many += "\t192.168.1." + std::to_string(i); sent += ",\"192.168.1." + std::to_string(i) + "\""; }
	std::replace(many.begin(), many.end(), '\t', ' ');
	io.AddInputCharactersUTF8(many.c_str());
	until([] { return false; }, 0.5);
	service.Send(Aligned);
	sends({ "lhsync", "Save" }, (R"("value":["192.168.1.50","192.168.1.51")" + sent + "]").c_str());
	check(click({ "lhsync", "Reset room" }), "there is a reset button");
	check(!service.Got("reset_room"), "resetting the room asks first");
	picture("reset");
	const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
	check(popups.Size == 1, "the question is open");
	if (popups.Size == 1 && popups[0].Window)
	{
		check(click({ "Reset room" }, popups[0].Window->Name), "it has a reset button");
		check(until([&] { return service.Got(R"("cmd":"reset_room")"); }, 3), "which resets the room");
	}
	// Another headset's alignment is loaded, and the warning about that headset is over.
	const auto resets = [&] { std::lock_guard l(service.mutex); return std::count_if(service.lines.begin(), service.lines.end(), [](const auto& line) { return line.find("reset_room") != std::string::npos; }); };
	const auto resetsBefore = resets();
	const char* const otherAlignment = R"({"type":"status","t":22,"state":"searching","warnings":["other_alignment"],"settings":{"hosts":[]}})";
	click({ "lhsync", "Reset room" });
	check(popups.Size == 1, "the question is open again");
	service.Send(otherAlignment);
	until([] { return false; }, 0.3);
	if (popups.Size == 1 && popups[0].Window)
	{
		const std::string window = popups[0].Window->Name;
		click({ "Reset room" }, window.c_str());
		until([] { return false; }, 0.3);
		check(resets() == resetsBefore, "the open question can't reset another headset's alignment");
		check(click({ "Cancel" }, window.c_str()), "it can be cancelled");
	}
	click({ "lhsync", "Reset room" });
	check(popups.Size == 0, "nor can it be asked");

	tab.Show(LHSyncTab::Page::Status);
	service.Send(Finding);
	until([] { return false; }, 0.3);
	picture("finding");
	service.Send(R"({"type":"status","t":23,"state":"no_hmd","warnings":["other_headset","other_alignment","part_old"],"headset":{"part":"2.0.0","ships":"2.0.1","updatable":true,"update":"update failed: no network"},"settings":{"hosts":[]}})");
	until([] { return false; }, 0.3);
	picture("other-headset");
	check(!click({ "lhsync", "Update" }), "another headset can't be updated by mistake");
	const auto realigns = [&] { std::lock_guard l(service.mutex); return std::count_if(service.lines.begin(), service.lines.end(), [](const auto& line) { return line.find("realign") != std::string::npos; }); };
	const auto before = realigns();
	click({ "lhsync", "Realign" });
	until([] { return false; }, 0.3);
	check(realigns() == before, "nor its alignment be forgotten");
	service.Send(otherAlignment);
	until([] { return false; }, 0.3);
	click({ "lhsync", "Realign" });
	until([] { return false; }, 0.3);
	check(realigns() == before, "also once the warning is over");
	service.Send(R"({"type":"status","t":24,"state":"searching","warnings":["other_alignment","part_old"],"headset":{"part":"2.0.0","ships":"2.0.1","updatable":true},"settings":{"hosts":[]}})");
	until([] { return false; }, 0.3);
	check(!click({ "lhsync", "Update" }), "nor can a headset be updated before it is known which one it is");
	service.Send(Finding);
	until([] { return false; }, 0.3);
	sends({ "lhsync", "Update" }, R"("cmd":"update_headset")");
	for (auto [lang, name] : { std::pair{ loc::Lang::Japanese, "ja" }, { loc::Lang::Chinese, "zh" }, { loc::Lang::Korean, "ko" } })
	{
		loc::SetLanguage(lang);
		service.Send(Aligned);
		until([] { return false; }, 0.2);
		for (auto [page, suffix] : { std::pair{ LHSyncTab::Page::Status, "-status" }, { LHSyncTab::Page::Details, "-details" }, { LHSyncTab::Page::Settings, "-settings" } })
		{
			tab.Show(page);
			picture((std::string(name) + suffix).c_str());
		}
	}
	loc::SetLanguage(loc::Lang::English);
	tab.Show(LHSyncTab::Page::Status);

	service.server.Stop();
	lhsync::platform::SleepMs(3200); // LHSync's patience
	frame();
	check(tab.InUse(), "still in use while the driver is there");
	picture("silent");
	driver = false;
	frame();
	check(!tab.InUse(), "no longer once the driver is gone");

	std::printf("%s\n", failures ? "FAILED" : "LHSync tab passed");
	return failures ? 1 : 0;
}
