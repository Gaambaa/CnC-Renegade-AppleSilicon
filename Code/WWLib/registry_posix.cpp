/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**	Copyright 2025 CnC Rebel Developers.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// RegistryClass for non-Windows platforms.
//
// The game keeps its settings in the Windows registry. Here the same keys and values live
// in a text file, by default ~/Library/Application Support/CnC_Rebel/registry.ini on macOS
// (or $XDG_CONFIG_HOME/cnc_rebel/registry.ini elsewhere). Set REBEL_REGISTRY_FILE to override.
//
// File format, one section per key:
//   [HKCU\Software\CnC_Rebel\Rebel\Options]
//   name=d:123        DWORD (ints, bools, floats stored as their bit pattern like on Windows)
//   name=s:text       string, UTF-8, percent-escaped
//   name=b:0a1b2c     binary, hex
// Key and value names are percent-escaped too.

#include "registry.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <sys/stat.h>

#include "wwdebug.h"

namespace {

enum class ValueType : char { Dword = 'd', String = 's', Binary = 'b' };

struct Value {
  ValueType type = ValueType::Dword;
  std::string data; // Dword/Binary: raw bytes; String: UTF-8
};

struct NoCaseLess {
  bool operator()(const std::string &a, const std::string &b) const { return strcasecmp(a.c_str(), b.c_str()) < 0; }
};

using ValueMap = std::map<std::string, Value, NoCaseLess>;
using KeyMap = std::map<std::string, ValueMap, NoCaseLess>;

// Game objects with static storage read settings from their constructors, before this file's
// own globals would be constructed; build the state on first use instead (and never destroy it,
// for the same reason at exit).
struct RegistryState {
  std::recursive_mutex mutex;
  KeyMap keys;
  bool loaded = false;
  std::vector<std::string> open_keys; // RegistryClass::Key indexes into this table
};
RegistryState &State() {
  static RegistryState *state = new RegistryState;
  return *state;
}

std::string root_name(HKEY root) {
  if (root == HKEY_LOCAL_MACHINE) return "HKLM";
  if (root == HKEY_CLASSES_ROOT) return "HKCR";
  if (root == HKEY_USERS) return "HKU";
  return "HKCU";
}

std::string make_key_path(HKEY root, const char *sub_key) {
  std::string path = root_name(root);
  if (sub_key && *sub_key) {
    path += '\\';
    path += sub_key;
  }
  std::replace(path.begin(), path.end(), '/', '\\');
  while (!path.empty() && path.back() == '\\') path.pop_back();
  return path;
}

std::string escape(const std::string &in) {
  static const char hex[] = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : in) {
    if (c < 0x20 || c == '%' || c == '=' || c == '[' || c == ']' || c == 0x7f) {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    } else {
      out += (char)c;
    }
  }
  return out;
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string unescape(const std::string &in) {
  std::string out;
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '%' && i + 2 < in.size()) {
      int hi = hex_value(in[i + 1]), lo = hex_value(in[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out += (char)((hi << 4) | lo);
        i += 2;
        continue;
      }
    }
    out += in[i];
  }
  return out;
}

std::string to_hex(const std::string &bytes) {
  static const char hex[] = "0123456789abcdef";
  std::string out;
  for (unsigned char c : bytes) {
    out += hex[c >> 4];
    out += hex[c & 15];
  }
  return out;
}

std::string from_hex(const std::string &in) {
  std::string out;
  for (size_t i = 0; i + 1 < in.size(); i += 2) {
    int hi = hex_value(in[i]), lo = hex_value(in[i + 1]);
    if (hi < 0 || lo < 0) break;
    out += (char)((hi << 4) | lo);
  }
  return out;
}

void make_dirs(const std::string &file) {
  for (size_t pos = 1; (pos = file.find('/', pos)) != std::string::npos; ++pos) {
    mkdir(file.substr(0, pos).c_str(), 0755);
  }
}

std::string storage_path() {
  if (const char *over = getenv("REBEL_REGISTRY_FILE")) return over;
  const char *home = getenv("HOME");
  std::string base = home ? home : ".";
#ifdef __APPLE__
  return base + "/Library/Application Support/CnC_Rebel/registry.ini";
#else
  if (const char *xdg = getenv("XDG_CONFIG_HOME")) return std::string(xdg) + "/cnc_rebel/registry.ini";
  return base + "/.config/cnc_rebel/registry.ini";
#endif
}

void load_locked() {
  if (State().loaded) return;
  State().loaded = true;
  std::ifstream in(storage_path());
  if (!in) return;
  std::string line, section;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == ';' || line[0] == '#') continue;
    if (line.front() == '[' && line.back() == ']') {
      section = unescape(line.substr(1, line.size() - 2));
      State().keys[section];
      continue;
    }
    size_t eq = line.find('=');
    if (eq == std::string::npos || line.size() < eq + 3 || line[eq + 2] != ':') continue;
    Value v;
    v.type = (ValueType)line[eq + 1];
    std::string payload = line.substr(eq + 3);
    switch (v.type) {
    case ValueType::String:
      v.data = unescape(payload);
      break;
    case ValueType::Dword:
    case ValueType::Binary:
      v.data = from_hex(payload);
      break;
    default:
      continue;
    }
    State().keys[section][unescape(line.substr(0, eq))] = v;
  }
}

void save_locked() {
  std::string path = storage_path();
  make_dirs(path);
  std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out) {
      WWDEBUG_WARNING(("Registry: cannot write %s\n", tmp.c_str()));
      return;
    }
    for (const auto &key : State().keys) {
      out << '[' << escape(key.first) << "]\n";
      for (const auto &val : key.second) {
        out << escape(val.first) << '=' << (char)val.second.type << ':';
        out << (val.second.type == ValueType::String ? escape(val.second.data) : to_hex(val.second.data)) << '\n';
      }
      out << '\n';
    }
  }
  rename(tmp.c_str(), path.c_str());
}

int open_key(const std::string &path) {
  for (size_t i = 0; i < State().open_keys.size(); ++i) {
    if (strcasecmp(State().open_keys[i].c_str(), path.c_str()) == 0) return (int)i;
  }
  State().open_keys.push_back(path);
  return (int)State().open_keys.size() - 1;
}

ValueMap *find_values(int key, bool create) {
  if (key < 0 || key >= (int)State().open_keys.size()) return nullptr;
  auto it = State().keys.find(State().open_keys[key]);
  if (it != State().keys.end()) return &it->second;
  if (!create) return nullptr;
  return &State().keys[State().open_keys[key]];
}

const Value *find_value(int key, const char *name) {
  ValueMap *values = find_values(key, false);
  if (!values) return nullptr;
  auto it = values->find(name ? name : "");
  return it == values->end() ? nullptr : &it->second;
}

void set_value(int key, const char *name, ValueType type, const void *data, size_t size) {
  ValueMap *values = find_values(key, true);
  Value &v = (*values)[name ? name : ""];
  v.type = type;
  v.data.assign(static_cast<const char *>(data), size);
  save_locked();
}

// WCHAR <-> UTF-8. WCHAR is wchar_t today and becomes char16_t in the 64-bit text work;
// both are handled by treating surrogate pairs explicitly.
std::string wide_to_utf8(const WCHAR *text) {
  std::string out;
  if (!text) return out;
  for (const WCHAR *p = text; *p; ++p) {
    uint32_t cp = (uint32_t)*p;
    if (cp >= 0xD800 && cp <= 0xDBFF && p[1] >= 0xDC00 && p[1] <= 0xDFFF) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint32_t)p[1] - 0xDC00);
      ++p;
    }
    if (cp < 0x80) {
      out += (char)cp;
    } else if (cp < 0x800) {
      out += (char)(0xC0 | (cp >> 6));
      out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += (char)(0xE0 | (cp >> 12));
      out += (char)(0x80 | ((cp >> 6) & 0x3F));
      out += (char)(0x80 | (cp & 0x3F));
    } else {
      out += (char)(0xF0 | (cp >> 18));
      out += (char)(0x80 | ((cp >> 12) & 0x3F));
      out += (char)(0x80 | ((cp >> 6) & 0x3F));
      out += (char)(0x80 | (cp & 0x3F));
    }
  }
  return out;
}

std::vector<WCHAR> utf8_to_wide(const std::string &in) {
  std::vector<WCHAR> out;
  for (size_t i = 0; i < in.size();) {
    unsigned char c = (unsigned char)in[i];
    uint32_t cp;
    int extra;
    if (c < 0x80) {
      cp = c;
      extra = 0;
    } else if ((c & 0xE0) == 0xC0) {
      cp = c & 0x1F;
      extra = 1;
    } else if ((c & 0xF0) == 0xE0) {
      cp = c & 0x0F;
      extra = 2;
    } else {
      cp = c & 0x07;
      extra = 3;
    }
    ++i;
    for (int k = 0; k < extra && i < in.size(); ++k, ++i) cp = (cp << 6) | ((unsigned char)in[i] & 0x3F);
    if (sizeof(WCHAR) == 2 && cp >= 0x10000) {
      cp -= 0x10000;
      out.push_back((WCHAR)(0xD800 + (cp >> 10)));
      out.push_back((WCHAR)(0xDC00 + (cp & 0x3FF)));
    } else {
      out.push_back((WCHAR)cp);
    }
  }
  out.push_back(0);
  return out;
}

} // namespace

bool RegistryClass::IsLocked = false;

bool RegistryClass::Exists(const HKEY root, const char *sub_key) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  load_locked();
  return State().keys.find(make_key_path(root, sub_key)) != State().keys.end();
}

bool RegistryClass::Exists(const char *sub_key) { return Exists(HKEY_CURRENT_USER, sub_key); }

RegistryClass::RegistryClass(const HKEY root, const char *sub_key, bool create) : Key(-1), IsValid(false) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  load_locked();
  std::string path = make_key_path(root, sub_key);
  bool exists = State().keys.find(path) != State().keys.end();
  if (!exists && !(create && !IsLocked)) return;
  if (!exists) {
    State().keys[path];
    save_locked();
  }
  Key = open_key(path);
  IsValid = true;
}

RegistryClass::RegistryClass(const char *sub_key, bool create) : RegistryClass(HKEY_CURRENT_USER, sub_key, create) {}

RegistryClass::~RegistryClass() = default;

int RegistryClass::Get_Int(const char *name, int def_value) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const Value *v = find_value(Key, name);
  if (!v || v->type != ValueType::Dword || v->data.size() != sizeof(int32_t)) return def_value;
  int32_t value;
  memcpy(&value, v->data.data(), sizeof(value));
  return value;
}

void RegistryClass::Set_Int(const char *name, int value) {
  if (IsLocked || !IsValid) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  int32_t v = value;
  set_value(Key, name, ValueType::Dword, &v, sizeof(v));
}

bool RegistryClass::Get_Bool(const char *name, bool def_value) { return Get_Int(name, def_value) != 0; }

void RegistryClass::Set_Bool(const char *name, bool value) { Set_Int(name, value ? 1 : 0); }

float RegistryClass::Get_Float(const char *name, float def_value) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const Value *v = find_value(Key, name);
  if (!v || v->type != ValueType::Dword || v->data.size() != sizeof(float)) return def_value;
  float value;
  memcpy(&value, v->data.data(), sizeof(value));
  return value;
}

void RegistryClass::Set_Float(const char *name, float value) {
  if (IsLocked || !IsValid) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  set_value(Key, name, ValueType::Dword, &value, sizeof(value));
}

int RegistryClass::Get_Bin_Size(const char *name) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const Value *v = find_value(Key, name);
  return v ? (int)v->data.size() : 0;
}

void RegistryClass::Get_Bin(const char *name, void *buffer, int buffer_size) {
  WWASSERT(buffer != nullptr && buffer_size > 0);
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const Value *v = find_value(Key, name);
  if (!v) return;
  memcpy(buffer, v->data.data(), std::min<size_t>((size_t)buffer_size, v->data.size()));
}

void RegistryClass::Set_Bin(const char *name, const void *buffer, int buffer_size) {
  WWASSERT(buffer != nullptr && buffer_size > 0);
  if (IsLocked || !IsValid) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  set_value(Key, name, ValueType::Binary, buffer, (size_t)buffer_size);
}

void RegistryClass::Get_String(const char *name, StringClass &string, const char *default_string) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const Value *v = find_value(Key, name);
  if (v && v->type == ValueType::String) {
    string = v->data.c_str();
  } else {
    string = default_string ? default_string : "";
  }
}

char *RegistryClass::Get_String(const char *name, char *value, int value_size, const char *default_string) {
  WWASSERT(value != nullptr && value_size > 0);
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const Value *v = find_value(Key, name);
  const char *src = (v && v->type == ValueType::String) ? v->data.c_str() : default_string;
  snprintf(value, (size_t)value_size, "%s", src ? src : "");
  return value;
}

void RegistryClass::Set_String(const char *name, const char *value) {
  if (IsLocked || !IsValid) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const char *text = value ? value : "";
  set_value(Key, name, ValueType::String, text, strlen(text));
}

void RegistryClass::Get_String(const WCHAR *name, WideStringClass &string, const WCHAR *default_string) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  const Value *v = find_value(Key, wide_to_utf8(name).c_str());
  if (v && v->type == ValueType::String) {
    std::vector<WCHAR> wide = utf8_to_wide(v->data);
    string = wide.data();
  } else {
    string = default_string ? default_string : L"";
  }
}

void RegistryClass::Set_String(const WCHAR *name, const WCHAR *value) {
  if (IsLocked || !IsValid) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  std::string text = wide_to_utf8(value);
  set_value(Key, wide_to_utf8(name).c_str(), ValueType::String, text.data(), text.size());
}

void RegistryClass::Get_Value_List(DynamicVectorClass<StringClass> &list) {
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  ValueMap *values = find_values(Key, false);
  if (!values) return;
  for (const auto &v : *values) list.Add(StringClass(v.first.c_str()));
}

void RegistryClass::Delete_Value(const char *name) {
  if (IsLocked || !IsValid) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  if (ValueMap *values = find_values(Key, false)) {
    values->erase(name ? name : "");
    save_locked();
  }
}

void RegistryClass::Deleta_All_Values() {
  if (IsLocked || !IsValid) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  if (ValueMap *values = find_values(Key, false)) {
    values->clear();
    save_locked();
  }
}

void RegistryClass::Delete_Registry_Tree(HKEY root, char *path) {
  if (IsLocked) return;
  std::lock_guard<std::recursive_mutex> lock(State().mutex);
  load_locked();
  std::string prefix = make_key_path(root, path);
  for (auto it = State().keys.begin(); it != State().keys.end();) {
    const std::string &k = it->first;
    bool match = strcasecmp(k.c_str(), prefix.c_str()) == 0 ||
                 (k.size() > prefix.size() && strncasecmp(k.c_str(), prefix.c_str(), prefix.size()) == 0 &&
                  k[prefix.size()] == '\\');
    it = match ? State().keys.erase(it) : std::next(it);
  }
  save_locked();
}

void RegistryClass::Delete_Registry_Tree(char *path) { Delete_Registry_Tree(HKEY_CURRENT_USER, path); }

// The INI import/export helpers are only used by the Windows tools; not needed by the game.
void RegistryClass::Load_Registry(const char *, HKEY, const char *, const char *) {
  WWDEBUG_WARNING(("RegistryClass::Load_Registry is not supported on this platform\n"));
}

void RegistryClass::Load_Registry(const char *filename, char *old_path, char *new_path) {
  Load_Registry(filename, HKEY_CURRENT_USER, old_path, new_path);
}

void RegistryClass::Save_Registry(const char *, HKEY, const char *) {
  WWDEBUG_WARNING(("RegistryClass::Save_Registry is not supported on this platform\n"));
}

void RegistryClass::Save_Registry(const char *filename, char *path) { Save_Registry(filename, HKEY_CURRENT_USER, path); }

// Migration from the old Westwood keys only makes sense for Windows installs.
bool RegistryClass::Migrate_Registry(HKEY, const char *, HKEY, const char *) { return false; }
