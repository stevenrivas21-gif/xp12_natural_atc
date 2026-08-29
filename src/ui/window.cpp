/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 *
 * The plugin's window. X-Plane has no ImGui integration of its own, so
 * this file also carries the glue: an invisible full-screen XPLM window
 * captures mouse and keyboard, and a draw callback in the window phase
 * renders ImGui over the top with the fixed-function GL state saved and
 * restored around it.
 */

#include "ui/window.hpp"

#include "atc/brief.hpp"
#include "atc/radio.hpp"
#include "atc/session.hpp"
#include "atc/spoken.hpp"
#include "core/logging.hpp"
#include "core/paths.hpp"
#include "net/mistral.hpp"
#include "net/simbrief_client.hpp"
#include "net/simbrief_ofp.hpp"
#include "persist/keychain.hpp"
#include "persist/settings.hpp"
#include "sim/traffic_context.hpp"
#include "sim/xplane_context.hpp"
#include "ui/clipboard.hpp"

#include <imgui.h>
#include <imgui_impl_opengl2.h>

#include <XPLMDataAccess.h>
#include <XPLMDisplay.h>
#include <XPLMGraphics.h>
#include <XPLMProcessing.h>
#include <XPLMUtilities.h>

#if defined(__APPLE__)
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ui {
namespace {

constexpr const char *kKeychainService = "com.natural_atc.mistral";
constexpr const char *kKeychainAccount = "default";

XPLMWindowID capture_ = nullptr;
bool visible_ = false;
bool reset_pending_ = false;
double last_frame_time_ = 0.0;
float geometry_save_timer_ = 0.0f;

// Text buffers. ImGui needs stable storage, and these double as the
// place an edit lives until the user commits it.
char callsign_buf_[96] = {};
char api_key_buf_[256] = {};
char text_input_buf_[256] = {};
char simbrief_buf_[16] = {};
char aircraft_buf_[16] = {};
bool buffers_ready_ = false;

float toast_timer_ = 0.0f;
char toast_[160] = {};

size_t last_log_size_ = 0;

// ── Palette ─────────────────────────────────────────────────────
// A radio panel, not a web page: dark, low-chroma, with one amber
// accent for anything live.
const ImVec4 kAmber{0.98f, 0.70f, 0.22f, 1.0f};
const ImVec4 kGreen{0.42f, 0.82f, 0.48f, 1.0f};
const ImVec4 kRed{0.93f, 0.42f, 0.38f, 1.0f};
const ImVec4 kDim{0.58f, 0.60f, 0.64f, 1.0f};
const ImVec4 kPilot{0.62f, 0.78f, 0.98f, 1.0f};

void toast(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(toast_, sizeof(toast_), fmt, args);
  va_end(args);
  toast_timer_ = 4.0f;
}

double xp_time() {
  static XPLMDataRef dr = nullptr;
  if (!dr)
    dr = XPLMFindDataRef("sim/time/total_running_time_sec");
  return dr ? static_cast<double>(XPLMGetDataf(dr)) : 0.0;
}

void copy_to(char *dst, size_t n, const std::string &src) {
  std::snprintf(dst, n, "%s", src.c_str());
}

void ensure_buffers() {
  if (buffers_ready_)
    return;
  copy_to(callsign_buf_, sizeof(callsign_buf_), settings::callsign());
  copy_to(aircraft_buf_, sizeof(aircraft_buf_), settings::aircraft_type());
  std::snprintf(simbrief_buf_, sizeof(simbrief_buf_), "%d",
                settings::simbrief_pilot_id());
  buffers_ready_ = true;
}

void label_value(const char *label, const std::string &value,
                 const ImVec4 &color = ImVec4(1, 1, 1, 1)) {
  ImGui::TextColored(kDim, "%s", label);
  ImGui::SameLine(160.0f);
  ImGui::TextColored(color, "%s", value.empty() ? "--" : value.c_str());
}

std::string mhz_text(float mhz) {
  if (mhz <= 0.0f)
    return {};
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.3f", mhz);
  return buf;
}

// ── Radio tab ───────────────────────────────────────────────────

void draw_status_strip(const xplane_context::XPlaneContext &ctx) {
  const atc::radio::Status st = atc::radio::status();
  ImVec4 color = kDim;
  switch (st) {
  case atc::radio::Status::Listening:
    color = kRed;
    break;
  case atc::radio::Status::Thinking:
    color = kAmber;
    break;
  case atc::radio::Status::Transmitting:
    color = kGreen;
    break;
  case atc::radio::Status::Idle:
    color = kDim;
    break;
  }
  ImGui::TextColored(color, "%s", "\xe2\x97\x8f"); // filled dot
  ImGui::SameLine();
  ImGui::TextColored(color, "%s", atc::radio::status_label());

  const atc::ControllerId id = atc::resolve_controller(ctx);
  ImGui::SameLine(150.0f);
  if (id.valid()) {
    ImGui::Text("%s", id.name.c_str());
    ImGui::SameLine();
    ImGui::TextColored(kDim, "on %.3f", id.freq_khz / 1000.0);
  } else {
    const float mhz = ctx.active_com == 2 ? ctx.com2_freq_mhz : ctx.com1_freq_mhz;
    ImGui::TextColored(kDim, "no controller on %.3f", mhz);
  }

  ImGui::SameLine(ImGui::GetWindowWidth() - 110.0f);
  if (atc::callsign_known(id))
    ImGui::TextColored(kGreen, "%s", atc::known_callsign(id).c_str());
  else
    ImGui::TextColored(kDim, "not identified");
}

void draw_radio_tab(const xplane_context::XPlaneContext &ctx) {
  draw_status_strip(ctx);
  ImGui::Separator();

  const std::string err = atc::radio::last_error();
  if (!err.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, kRed);
    ImGui::TextWrapped("%s", err.c_str());
    ImGui::PopStyleColor();
    ImGui::Separator();
  }

  const float input_height = settings::text_input_enabled() ? 62.0f : 30.0f;
  ImGui::BeginChild("log", ImVec2(0, -input_height), true);
  const auto &entries = atc::radio::log();
  if (entries.empty()) {
    ImGui::TextColored(kDim, "Nothing on frequency yet.");
    ImGui::Spacing();
    ImGui::TextWrapped(
        "Bind a key or a yoke switch to the command natural_atc/ptt in "
        "X-Plane's Keyboard or Joystick settings, then hold it and talk.");
  }
  for (const auto &e : entries) {
    ImGui::PushStyleColor(ImGuiCol_Text, e.from_pilot ? kPilot : kAmber);
    ImGui::TextUnformatted(e.speaker.c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine(90.0f);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(e.text.c_str());
    ImGui::PopTextWrapPos();
    if (!e.note.empty() || e.degraded) {
      ImGui::Indent(90.0f);
      if (e.degraded)
        ImGui::TextColored(kDim, "(plain phrasing - the model was "
                                 "unavailable)");
      if (!e.note.empty())
        ImGui::TextColored(kDim, "%s", e.note.c_str());
      ImGui::Unindent(90.0f);
    }
    ImGui::Spacing();
  }
  // Follow new traffic, but leave the user alone while they scroll back.
  if (entries.size() != last_log_size_) {
    last_log_size_ = entries.size();
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 40.0f)
      ImGui::SetScrollHereY(1.0f);
  }
  ImGui::EndChild();

  if (settings::text_input_enabled()) {
    ImGui::SetNextItemWidth(-88.0f);
    const bool submitted = ImGui::InputTextWithHint(
        "##say", "Type a transmission instead of speaking it",
        text_input_buf_, sizeof(text_input_buf_),
        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const bool clicked = ImGui::Button("Transmit", ImVec2(80, 0));
    if ((submitted || clicked) && text_input_buf_[0] != '\0') {
      atc::radio::submit_text(text_input_buf_);
      text_input_buf_[0] = '\0';
      ImGui::SetKeyboardFocusHere(-1);
    }
  }
}

// ── Flight tab ──────────────────────────────────────────────────

void frequency_row(const char *label, const xplane_context::AirportFrequencies &f,
                   xplane_context::FrequencyType type) {
  const float mhz = f.first_mhz(type);
  if (mhz <= 0.0f)
    return;
  ImGui::TextColored(kDim, "%s", label);
  ImGui::SameLine(160.0f);
  char btn[48];
  std::snprintf(btn, sizeof(btn), "%.3f##%s", mhz, label);
  if (ImGui::Button(btn)) {
    xplane_context::set_standby_freq(
        static_cast<uint32_t>(mhz * 1000.0f + 0.5f));
    toast("%.3f set as standby on COM%d", mhz, settings::active_com());
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Put this frequency in the active COM's standby slot");
}

void draw_flight_tab(const xplane_context::XPlaneContext &ctx) {
  ImGui::SeparatorText("Airport");
  label_value("Field", ctx.nearest_airport_name.empty()
                           ? ctx.nearest_airport_id
                           : ctx.nearest_airport_name + " (" +
                                 ctx.nearest_airport_id + ")");
  label_value("Control", ctx.is_towered_airport ? "Towered" : "Uncontrolled");
  label_value("Runway in use", ctx.active_runway, kAmber);
  {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%03d at %d kt",
                  static_cast<int>(ctx.wind_direction_deg),
                  static_cast<int>(ctx.wind_speed_kt));
    label_value("Wind", buf);
    std::snprintf(buf, sizeof(buf), "%d hPa / %.2f inHg", ctx.qnh_hpa,
                  ctx.qnh_inhg);
    label_value("Altimeter", buf);
  }

  ImGui::SeparatorText("Frequencies");
  const auto &F = ctx.airport_freqs;
  using FT = xplane_context::FrequencyType;
  frequency_row("ATIS", F, FT::ATIS);
  frequency_row("Delivery", F, FT::DELIVERY);
  frequency_row("Ground", F, FT::GROUND);
  frequency_row("Tower", F, FT::TOWER);
  frequency_row("Approach", F, FT::APPROACH);
  frequency_row("Departure", F, FT::DEPARTURE);

  ImGui::SeparatorText("Flight plan");
  const simbrief_ofp::OfpData ofp = simbrief_ofp::get();
  if (ofp.valid) {
    label_value("Route", ofp.origin_icao + " to " + ofp.destination_icao);
    {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%d ft", ofp.cruise_alt_ft);
      label_value("Cruise", buf);
    }
    if (!ofp.sid_name.empty())
      label_value("Filed departure", ofp.sid_name);
    if (!ofp.fpl_first_fix.empty())
      label_value("First fix", ofp.fpl_first_fix);
    if (!ofp.raw_route.empty()) {
      ImGui::TextColored(kDim, "Filed route");
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextUnformatted(ofp.raw_route.c_str());
      ImGui::PopTextWrapPos();
    }
  } else {
    ImGui::TextColored(kDim,
                       "No flight plan loaded. Without one the controller "
                       "treats this as a VFR flight.");
  }
  const auto fetch_state = simbrief_client::status();
  ImGui::BeginDisabled(fetch_state == simbrief_client::FetchStatus::FETCHING ||
                       settings::simbrief_pilot_id() == 0);
  if (ImGui::Button("Fetch from SimBrief"))
    simbrief_client::fetch_async(settings::simbrief_pilot_id());
  ImGui::EndDisabled();
  ImGui::SameLine();
  switch (fetch_state) {
  case simbrief_client::FetchStatus::FETCHING:
    ImGui::TextColored(kAmber, "fetching...");
    break;
  case simbrief_client::FetchStatus::FAILED:
    ImGui::TextColored(kRed, "%s", simbrief_client::last_error().c_str());
    break;
  case simbrief_client::FetchStatus::SUCCESS:
    ImGui::TextColored(kGreen, "loaded");
    break;
  case simbrief_client::FetchStatus::IDLE:
    if (settings::simbrief_pilot_id() == 0)
      ImGui::TextColored(kDim, "set your pilot ID in Settings");
    break;
  }

  ImGui::SeparatorText("Standing clearances");
  const atc::Assignment &a = atc::state().assign;
  bool any = false;
  const auto flag = [&](bool on, const char *text) {
    if (!on)
      return;
    any = true;
    ImGui::BulletText("%s", text);
  };
  flag(a.ifr_clearance_issued, "IFR clearance issued");
  flag(a.taxi_cleared, "Cleared to taxi");
  flag(a.lineup_cleared, "Lined up and waiting");
  flag(a.takeoff_cleared, "Cleared for takeoff");
  flag(a.approach_cleared, "Cleared for the approach");
  flag(a.landing_cleared, "Cleared to land");
  if (a.squawk != 0) {
    any = true;
    ImGui::BulletText("Squawk %04d", a.squawk);
  }
  if (a.cleared_alt_ft > 0) {
    any = true;
    ImGui::BulletText("Cleared to %d ft", a.cleared_alt_ft);
  }
  if (!a.runway.empty()) {
    any = true;
    ImGui::BulletText("Runway %s", a.runway.c_str());
  }
  if (!any)
    ImGui::TextColored(kDim, "Nothing issued yet.");

  ImGui::Spacing();
  if (ImGui::Button("New flight - forget everything")) {
    atc::reset();
    atc::radio::clear_log();
    toast("Session cleared. No controller knows you now.");
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Clears standing clearances and every controller's "
                      "memory of your callsign");
}

// ── Settings tab ────────────────────────────────────────────────

void draw_api_key_row() {
  ImGui::SeparatorText("Mistral API key");
  const bool have = net::mistral::has_api_key();
  if (have) {
    ImGui::TextColored(kGreen, "Key saved (ends ...%s)",
                       net::mistral::key_hint().c_str());
  } else {
    ImGui::TextColored(kRed, "No key saved - the controller cannot hear or "
                             "answer you.");
  }
  ImGui::SetNextItemWidth(-190.0f);
  ImGui::InputText("##key", api_key_buf_, sizeof(api_key_buf_),
                   ImGuiInputTextFlags_Password);
  ImGui::SameLine();
  if (ImGui::Button("Paste")) {
    // X-Plane swallows Cmd+V before ImGui sees it, so pasting has to be
    // an explicit button.
    const std::string clip = ui::clipboard::read_system_text();
    if (clip.empty()) {
      toast("The clipboard is empty.");
    } else {
      copy_to(api_key_buf_, sizeof(api_key_buf_), clip);
      toast("Pasted %zu characters.", clip.size());
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Save")) {
    std::string key = api_key_buf_;
    while (!key.empty() && (key.back() == '\n' || key.back() == '\r' ||
                            key.back() == ' '))
      key.pop_back();
    if (key.empty()) {
      toast("Nothing to save.");
    } else if (keychain::set(kKeychainService, kKeychainAccount, key)) {
      settings::set_api_key_saved(true);
      net::mistral::refresh_credentials();
      std::memset(api_key_buf_, 0, sizeof(api_key_buf_));
      toast("Key saved to the system keychain.");
    } else {
      toast("The keychain refused to store the key.");
    }
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(!have);
  if (ImGui::Button("Delete")) {
    keychain::erase(kKeychainService, kKeychainAccount);
    settings::set_api_key_saved(false);
    net::mistral::refresh_credentials();
    toast("Key deleted.");
  }
  ImGui::EndDisabled();
  ImGui::TextColored(kDim, "Stored in the system keychain, never in a file "
                           "next to the plugin.");
}

void voice_combo(const char *label, const std::string &current,
                 void (*setter)(const std::string &)) {
  const auto &voices = net::mistral::voice_catalog();
  std::string shown = current;
  for (const auto &[id, name] : voices)
    if (id == current)
      shown = name;
  ImGui::SetNextItemWidth(260.0f);
  if (ImGui::BeginCombo(label, shown.c_str())) {
    for (const auto &[id, name] : voices) {
      const bool selected = id == current;
      if (ImGui::Selectable(name.c_str(), selected))
        setter(id);
      if (selected)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
}

void draw_settings_tab() {
  ensure_buffers();
  draw_api_key_row();

  ImGui::SeparatorText("You");
  ImGui::SetNextItemWidth(300.0f);
  if (ImGui::InputText("Callsign", callsign_buf_, sizeof(callsign_buf_),
                       ImGuiInputTextFlags_EnterReturnsTrue))
    settings::set_callsign(callsign_buf_);
  if (ImGui::IsItemDeactivatedAfterEdit())
    settings::set_callsign(callsign_buf_);
  ImGui::TextColored(kDim,
                     "Write it the way you say it: \"November One Two Three "
                     "Alpha Bravo\", \"Delta Two One\". Controllers only "
                     "learn it once you have said it on their frequency.");

  ImGui::SetNextItemWidth(120.0f);
  if (ImGui::InputText("Aircraft type", aircraft_buf_, sizeof(aircraft_buf_)))
    settings::set_aircraft_type(aircraft_buf_);
  ImGui::SameLine();
  ImGui::TextColored(kDim, "ICAO code; leave blank to use the loaded "
                           "aircraft");

  ImGui::SetNextItemWidth(120.0f);
  if (ImGui::InputText("SimBrief pilot ID", simbrief_buf_,
                       sizeof(simbrief_buf_),
                       ImGuiInputTextFlags_CharsDecimal))
    settings::set_simbrief_pilot_id(std::atoi(simbrief_buf_));

  ImGui::SeparatorText("Radio");
  int com = settings::active_com();
  ImGui::TextColored(kDim, "Transmit on");
  ImGui::SameLine(160.0f);
  if (ImGui::RadioButton("COM1", com == 1))
    settings::set_active_com(1);
  ImGui::SameLine();
  if (ImGui::RadioButton("COM2", com == 2))
    settings::set_active_com(2);

  float volume = settings::volume();
  ImGui::SetNextItemWidth(260.0f);
  if (ImGui::SliderFloat("Volume", &volume, 0.0f, 1.0f, "%.2f"))
    settings::set_volume(volume);

  float rate = settings::speech_rate();
  ImGui::SetNextItemWidth(260.0f);
  if (ImGui::SliderFloat("Speaking pace", &rate, 0.8f, 1.5f, "%.2fx"))
    settings::set_speech_rate(rate);
  ImGui::TextColored(kDim, "Above 1.0 speeds the controller up without "
                           "raising the pitch. Synthesised speech reads far "
                           "slower than a real controller talks.");

  bool skip_power = settings::skip_radio_power_check();
  if (ImGui::Checkbox("Transmit even when the avionics are off", &skip_power))
    settings::set_skip_radio_power_check(skip_power);
  bool silence = settings::disable_default_atc();
  if (ImGui::Checkbox("Silence X-Plane's own ATC", &silence))
    settings::set_disable_default_atc(silence);

  ImGui::SeparatorText("Voices");
  voice_combo("Tower", settings::voice_tower(), &settings::set_voice_tower);
  voice_combo("Ground", settings::voice_ground(), &settings::set_voice_ground);
  voice_combo("Radar / Center", settings::voice_center(),
              &settings::set_voice_center);

  ImGui::SeparatorText("Other");
  bool traffic = settings::traffic_features_enabled();
  if (ImGui::Checkbox("Let the controller see nearby traffic", &traffic))
    settings::set_traffic_features_enabled(traffic);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Read-only. The plugin reads the TCAS datarefs so the "
                      "controller can mention traffic; it never controls or "
                      "creates any aircraft.");
  bool text_in = settings::text_input_enabled();
  if (ImGui::Checkbox("Show the type-a-transmission box", &text_in))
    settings::set_text_input_enabled(text_in);
  bool dbg = settings::debug_logging();
  if (ImGui::Checkbox("Verbose logging", &dbg))
    settings::set_debug_logging(dbg);
}

// ── Diagnostics tab ─────────────────────────────────────────────

void draw_diagnostics_tab(const xplane_context::XPlaneContext &ctx) {
  ImGui::TextWrapped(
      "Everything the controller is allowed to say a number about, right "
      "now. The model receives this list and can only reference these slots "
      "- it is not able to state a number of its own.");
  ImGui::Spacing();

  const atc::Brief brief =
      atc::build(ctx, traffic_context::current(), std::string{});

  if (ImGui::BeginTable("facts", 3,
                        ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_ScrollY,
                        ImVec2(0, 260))) {
    ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 150.0f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, 110.0f);
    ImGui::TableSetupColumn("Spoken as");
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    for (const atc::Fact &f : brief.ledger.all()) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextColored(kAmber, "{%s}", f.token.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(f.display.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(f.spoken.c_str());
    }
    ImGui::EndTable();
  }

  ImGui::SeparatorText("Situation as the controller sees it");
  ImGui::BeginChild("situation", ImVec2(0, 200), true);
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(brief.situation.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndChild();

  ImGui::SeparatorText("Traffic seen");
  const auto &traffic = traffic_context::current();
  if (!settings::traffic_features_enabled())
    ImGui::TextColored(kDim, "Traffic awareness is switched off.");
  else if (traffic.targets.empty())
    ImGui::TextColored(kDim, "No other aircraft in range.");
  else
    for (size_t i = 0; i < traffic.targets.size() && i < 10; ++i) {
      const auto &t = traffic.targets[i];
      ImGui::Text("%-10s %-6s %5.1f nm  %6.0f ft",
                  t.callsign.empty() ? "?" : t.callsign.c_str(),
                  t.icao_type.empty() ? "?" : t.icao_type.c_str(),
                  t.distance_to_user_nm, t.alt_msl_ft);
    }
}

// ── XPLM input glue ─────────────────────────────────────────────

void wnd_draw(XPLMWindowID, void *) {}

// WantCaptureMouse reflects the previous frame's hit test, which is fine
// because the position is fed every frame from the draw callback.
bool imgui_wants_mouse(XPLMWindowID wnd, int x, int y) {
  int left, top, right, bottom;
  XPLMGetWindowGeometry(wnd, &left, &top, &right, &bottom);
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(static_cast<float>(x - left),
                      static_cast<float>(top - y));
  return io.WantCaptureMouse;
}

int wnd_click(XPLMWindowID wnd, int x, int y, XPLMMouseStatus s, void *) {
  if (!imgui_wants_mouse(wnd, x, y))
    return 0; // let X-Plane have it, so cockpit manipulators still work
  ImGuiIO &io = ImGui::GetIO();
  if (s == xplm_MouseDown)
    io.AddMouseButtonEvent(0, true);
  if (s == xplm_MouseUp)
    io.AddMouseButtonEvent(0, false);
  return 1;
}

int wnd_rclick(XPLMWindowID wnd, int x, int y, XPLMMouseStatus s, void *) {
  if (!imgui_wants_mouse(wnd, x, y))
    return 0;
  ImGuiIO &io = ImGui::GetIO();
  if (s == xplm_MouseDown)
    io.AddMouseButtonEvent(1, true);
  if (s == xplm_MouseUp)
    io.AddMouseButtonEvent(1, false);
  return 1;
}

int wnd_wheel(XPLMWindowID wnd, int x, int y, int, int clicks, void *) {
  if (!imgui_wants_mouse(wnd, x, y))
    return 0;
  ImGui::GetIO().AddMouseWheelEvent(0.0f, static_cast<float>(clicks));
  return 1;
}

XPLMCursorStatus wnd_cursor(XPLMWindowID, int, int, void *) {
  return xplm_CursorDefault;
}

void wnd_key(XPLMWindowID, char key, XPLMKeyFlags flags, char vkey, void *,
             int losing_focus) {
  ImGuiIO &io = ImGui::GetIO();
  if (losing_focus) {
    io.AddFocusEvent(false);
    return;
  }
  // Only swallow keys while a text field is active; otherwise X-Plane
  // needs them for command bindings, including push-to-talk.
  if (!io.WantTextInput)
    return;

  const bool down = (flags & xplm_DownFlag) != 0;
  const bool up = (flags & xplm_UpFlag) != 0;
  ImGuiKey mapped = ImGuiKey_None;
  switch (vkey) {
  case XPLM_VK_BACK:
    mapped = ImGuiKey_Backspace;
    break;
  case XPLM_VK_DELETE:
    mapped = ImGuiKey_Delete;
    break;
  case XPLM_VK_RETURN:
    mapped = ImGuiKey_Enter;
    break;
  case XPLM_VK_LEFT:
    mapped = ImGuiKey_LeftArrow;
    break;
  case XPLM_VK_RIGHT:
    mapped = ImGuiKey_RightArrow;
    break;
  case XPLM_VK_HOME:
    mapped = ImGuiKey_Home;
    break;
  case XPLM_VK_END:
    mapped = ImGuiKey_End;
    break;
  case XPLM_VK_TAB:
    mapped = ImGuiKey_Tab;
    break;
  default:
    break;
  }
  // Feed press and release both, or a held key never lifts and backspace
  // eats the whole field.
  if (mapped != ImGuiKey_None) {
    if (down)
      io.AddKeyEvent(mapped, true);
    if (up)
      io.AddKeyEvent(mapped, false);
  }
  if (down && key >= 32 && key < 127)
    io.AddInputCharacter(static_cast<unsigned>(key));
  if (down && vkey == XPLM_VK_ESCAPE)
    toggle();
}

void create_capture_window() {
  if (capture_)
    return;
  int l, t, r, b;
  XPLMGetScreenBoundsGlobal(&l, &t, &r, &b);
  XPLMCreateWindow_t p{};
  p.structSize = sizeof(p);
  p.left = l;
  p.bottom = b;
  p.right = r;
  p.top = t;
  p.visible = 1;
  p.drawWindowFunc = wnd_draw;
  p.handleMouseClickFunc = wnd_click;
  p.handleKeyFunc = wnd_key;
  p.handleCursorFunc = wnd_cursor;
  p.handleMouseWheelFunc = wnd_wheel;
  p.handleRightClickFunc = wnd_rclick;
  p.decorateAsFloatingWindow = xplm_WindowDecorationNone;
  p.layer = xplm_WindowLayerFloatingWindows;
  capture_ = XPLMCreateWindowEx(&p);
}

void draw_window_body() {
  const auto &ctx = xplane_context::get();
  if (ImGui::BeginTabBar("tabs")) {
    if (ImGui::BeginTabItem("Radio")) {
      draw_radio_tab(ctx);
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Flight")) {
      draw_flight_tab(ctx);
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Settings")) {
      draw_settings_tab();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Diagnostics")) {
      draw_diagnostics_tab(ctx);
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }

  if (toast_timer_ > 0.0f) {
    toast_timer_ -= ImGui::GetIO().DeltaTime;
    ImGui::Separator();
    ImGui::TextColored(kAmber, "%s", toast_);
  }
}

int draw_phase(XPLMDrawingPhase, int, void *) {
  if (!visible_)
    return 1;

  int gl, gt, gr, gb;
  XPLMGetScreenBoundsGlobal(&gl, &gt, &gr, &gb);
  const int sw = gr - gl;
  const int sh = gt - gb;
  if (sw <= 0 || sh <= 0)
    return 1;

  if (capture_) {
    int wl, wt, wr, wb;
    XPLMGetWindowGeometry(capture_, &wl, &wt, &wr, &wb);
    if (wl != gl || wb != gb || wr != gr || wt != gt)
      XPLMSetWindowGeometry(capture_, gl, gt, gr, gb);
  }

  GLint prev_viewport[4];
  glGetIntegerv(GL_VIEWPORT, prev_viewport);
  glPushAttrib(GL_TRANSFORM_BIT | GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT |
               GL_DEPTH_BUFFER_BIT | GL_SCISSOR_BIT | GL_TEXTURE_BIT);
  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();

  glDisable(GL_DEPTH_TEST);
  glDisable(GL_LIGHTING);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glViewport(0, 0, sw, sh);
  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glOrtho(0, sw, sh, 0, -1, 1); // ImGui wants a top-left origin
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();

  ImGuiIO &io = ImGui::GetIO();
  const double now = xp_time();
  io.DeltaTime = static_cast<float>(std::max(now - last_frame_time_, 0.001));
  last_frame_time_ = now;
  io.DisplaySize = ImVec2(static_cast<float>(sw), static_cast<float>(sh));

  int mx, my;
  XPLMGetMouseLocationGlobal(&mx, &my);
  io.AddMousePosEvent(static_cast<float>(mx - gl), static_cast<float>(gt - my));

  ImGui_ImplOpenGL2_NewFrame();
  ImGui::NewFrame();

  if (reset_pending_) {
    const ImVec2 size(660, 580);
    ImGui::SetNextWindowPos(ImVec2((sw - size.x) * 0.5f, (sh - size.y) * 0.5f),
                            ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    reset_pending_ = false;
  } else {
    const float x = settings::window_x();
    const float y = settings::window_y();
    if (x >= 0.0f && y >= 0.0f)
      ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_FirstUseEver);
    else
      ImGui::SetNextWindowPos(ImVec2((sw - 660) * 0.5f, (sh - 580) * 0.5f),
                              ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(
        ImVec2(settings::window_w(), settings::window_h()),
        ImGuiCond_FirstUseEver);
  }
  ImGui::SetNextWindowSizeConstraints(ImVec2(520, 380), ImVec2(2400, 1600));

  bool open = true;
  if (ImGui::Begin("Natural ATC", &open, ImGuiWindowFlags_NoCollapse)) {
    draw_window_body();

    const ImVec2 pos = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    if (pos.x != settings::window_x() || pos.y != settings::window_y() ||
        size.x != settings::window_w() || size.y != settings::window_h()) {
      settings::set_window_geometry(pos.x, pos.y, size.x, size.y);
      geometry_save_timer_ = 0.6f;
    }
    if (geometry_save_timer_ > 0.0f) {
      geometry_save_timer_ -= io.DeltaTime;
      if (geometry_save_timer_ <= 0.0f)
        settings::save();
    }
  }
  ImGui::End();
  if (!open)
    toggle();

  // Hold XPLM keyboard focus only while a text field wants it, so command
  // bindings keep firing the rest of the time.
  if (capture_ && visible_) {
    const bool want = io.WantTextInput;
    const bool have = XPLMHasKeyboardFocus(capture_) != 0;
    if (want && !have)
      XPLMTakeKeyboardFocus(capture_);
    else if (!want && have)
      XPLMTakeKeyboardFocus(nullptr);
  }

  ImGui::Render();
  ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());

  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();
  glPopAttrib();
  glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2],
             prev_viewport[3]);
  return 1;
}

void apply_style() {
  ImGui::StyleColorsDark();
  ImGuiStyle &s = ImGui::GetStyle();
  s.WindowRounding = 8.0f;
  s.FrameRounding = 4.0f;
  s.GrabRounding = 4.0f;
  s.TabRounding = 4.0f;
  s.ScrollbarRounding = 6.0f;
  s.WindowPadding = ImVec2(12, 10);
  s.FramePadding = ImVec2(8, 5);
  s.ItemSpacing = ImVec2(8, 7);
  s.SeparatorTextBorderSize = 1.0f;

  ImVec4 *c = s.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0.09f, 0.09f, 0.10f, 0.97f);
  c[ImGuiCol_ChildBg] = ImVec4(0.07f, 0.07f, 0.08f, 1.00f);
  c[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.16f, 0.18f, 1.00f);
  c[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.22f, 0.25f, 1.00f);
  c[ImGuiCol_TitleBgActive] = ImVec4(0.14f, 0.14f, 0.16f, 1.00f);
  c[ImGuiCol_Button] = ImVec4(0.20f, 0.20f, 0.23f, 1.00f);
  c[ImGuiCol_ButtonHovered] = ImVec4(0.30f, 0.26f, 0.16f, 1.00f);
  c[ImGuiCol_ButtonActive] = kAmber;
  c[ImGuiCol_Tab] = ImVec4(0.13f, 0.13f, 0.15f, 1.00f);
  c[ImGuiCol_TabHovered] = ImVec4(0.30f, 0.26f, 0.16f, 1.00f);
  c[ImGuiCol_TabSelected] = ImVec4(0.24f, 0.20f, 0.10f, 1.00f);
  c[ImGuiCol_Header] = ImVec4(0.22f, 0.19f, 0.11f, 1.00f);
  c[ImGuiCol_HeaderHovered] = ImVec4(0.32f, 0.27f, 0.15f, 1.00f);
  c[ImGuiCol_SliderGrab] = kAmber;
  c[ImGuiCol_CheckMark] = kAmber;
  c[ImGuiCol_Separator] = ImVec4(0.26f, 0.26f, 0.29f, 1.00f);
}

} // namespace

void init() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  static std::string ini = paths::config_dir() + "/imgui.ini";
  io.IniFilename = ini.c_str();
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  apply_style();
  ImGui_ImplOpenGL2_Init();
  last_frame_time_ = xp_time();
  XPLMRegisterDrawCallback(draw_phase, xplm_Phase_Window, 1, nullptr);
}

void stop() {
  XPLMUnregisterDrawCallback(draw_phase, xplm_Phase_Window, 1, nullptr);
  if (capture_) {
    XPLMDestroyWindow(capture_);
    capture_ = nullptr;
  }
  ImGui_ImplOpenGL2_Shutdown();
  ImGui::DestroyContext();
  buffers_ready_ = false;
}

bool visible() { return visible_; }

void toggle() {
  visible_ = !visible_;
  if (visible_)
    create_capture_window();
  if (!capture_)
    return;
  XPLMSetWindowIsVisible(capture_, visible_ ? 1 : 0);
  if (visible_)
    XPLMBringWindowToFront(capture_);
  else
    XPLMTakeKeyboardFocus(nullptr);
}

void reset_position() {
  reset_pending_ = true;
  if (!visible_)
    toggle();
}

} // namespace ui
