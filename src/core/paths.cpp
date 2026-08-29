/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "core/paths.hpp"

#include "core/logging.hpp"

#include <XPLMPlugin.h>
#include <XPLMUtilities.h>

#include <sys/stat.h>

namespace paths {
namespace {

std::string xplane_root_;
std::string plugin_dir_;
std::string config_dir_;
std::string cifp_dir_;
std::string atc_dat_;

// XPLMGetSystemPath still hands back an HFS path ("Volume:X-Plane 12:")
// on some macOS installs when native paths were not enabled early
// enough. Convert defensively rather than failing every file open.
std::string to_posix(std::string s) {
#if defined(__APPLE__)
  if (s.find(':') != std::string::npos && s.find('/') == std::string::npos) {
    const auto colon = s.find(':');
    std::string posix = s.substr(colon + 1);
    for (char &c : posix)
      if (c == ':')
        c = '/';
    s = "/" + posix;
  }
#endif
  return s;
}

std::string with_trailing_slash(std::string s) {
  if (!s.empty() && s.back() != '/' && s.back() != '\\')
    s += '/';
  return s;
}

std::string strip_trailing_slash(std::string s) {
  while (!s.empty() && (s.back() == '/' || s.back() == '\\'))
    s.pop_back();
  return s;
}

void make_dir(const std::string &p) {
#if defined(_WIN32)
  ::_mkdir(p.c_str());
#else
  ::mkdir(p.c_str(), 0755);
#endif
}

} // namespace

bool exists(const std::string &p) {
  struct stat st {};
  return !p.empty() && ::stat(p.c_str(), &st) == 0;
}

void init() {
  char raw[2048] = {};
  XPLMGetSystemPath(raw);
  xplane_root_ = with_trailing_slash(to_posix(raw));

  // XPLMGetPluginInfo hands back the path of the .xpl itself:
  //   <root>/Resources/plugins/NaturalATC/mac_x64/NaturalATC.xpl
  // The plugin directory is two levels up from that.
  char xpl[2048] = {};
  XPLMGetPluginInfo(XPLMGetMyID(), nullptr, xpl, nullptr, nullptr);
  std::string p = to_posix(xpl);
  for (int up = 0; up < 2; ++up) {
    const auto slash = p.find_last_of("/\\");
    if (slash == std::string::npos)
      break;
    p.erase(slash);
  }
  plugin_dir_ = strip_trailing_slash(p);

  config_dir_ = plugin_dir_ + "/config";
  make_dir(config_dir_);

  const std::string custom_cifp = xplane_root_ + "Custom Data/CIFP";
  const std::string default_cifp =
      xplane_root_ + "Resources/default data/CIFP";
  if (exists(custom_cifp))
    cifp_dir_ = custom_cifp;
  else if (exists(default_cifp))
    cifp_dir_ = default_cifp;

  const std::string atc =
      xplane_root_ + "Custom Data/1200 atc data/Earth nav data/atc.dat";
  if (exists(atc))
    atc_dat_ = atc;

  logging::info("paths: root=%s plugin=%s cifp=%s atc.dat=%s",
                xplane_root_.c_str(), plugin_dir_.c_str(),
                cifp_dir_.empty() ? "(none)" : cifp_dir_.c_str(),
                atc_dat_.empty() ? "(none)" : "found");
}

const std::string &xplane_root() { return xplane_root_; }
const std::string &plugin_dir() { return plugin_dir_; }
const std::string &config_dir() { return config_dir_; }
const std::string &cifp_dir() { return cifp_dir_; }
const std::string &atc_dat() { return atc_dat_; }

} // namespace paths
