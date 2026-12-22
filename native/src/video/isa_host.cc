// SPDX-License-Identifier: GPL-3.0-only
// The Kodi side of the add-on ABI, as much of it as inputstream.adaptive uses. Modelled on Kodi's
// xbmc/addons/interfaces/{AddonBase,Filesystem,General,Network}.cpp and InputStreamAddon.cpp.
#include "isa_host.h"

#include "core/ua.h"

#include <kodi/c-api/filesystem.h>
#include <kodi/c-api/general.h>
#include <kodi/c-api/gui/definitions.h>
#include <kodi/c-api/gui/dialogs/ok.h>
#include <kodi/c-api/gui/dialogs/select.h>
#include <kodi/c-api/gui/general.h>
#include <kodi/c-api/network.h>

#include <curl/curl.h>
#include <dirent.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
constexpr int ADDON_INSTANCE_INPUTSTREAM = 105;          // kodi/versions.h
constexpr const char* INPUTSTREAM_API_VERSION = "3.4.1"; // ADDON_INSTANCE_VERSION_INPUTSTREAM
constexpr const char* ADDON_ID = "inputstream.adaptive";
constexpr const char* USER_AGENT = CAVEA_UA;
constexpr size_t PACKET_PADDING = 64; // AV_INPUT_BUFFER_PADDING_SIZE

std::string g_addonDir;
std::string g_userDir;

// resources/settings.xml defaults.
const std::map<std::string, std::string> SETTINGS = {
    {"adaptivestream.type", "default"},
    {"adaptivestream.res.max", "auto"},
    {"adaptivestream.res.secure.max", "auto"},
    {"adaptivestream.res.rangelimit", "disabled"},
    {"adaptivestream.bandwidth.init.auto", "true"},
    {"adaptivestream.bandwidth.init", "4000"},
    {"adaptivestream.bandwidth.min", "0"},
    {"adaptivestream.bandwidth.max", "0"},
    {"adaptivestream.streamselection.mode", "manual-v"},
    {"adaptivestream.test.mode", "switch-segments"},
    {"adaptivestream.test.segments.video", "2"},
    {"adaptivestream.test.segments.audio", "0"},
    {"ASSUREDBUFFERDURATION", "60"},
    {"MAXBUFFERDURATION", "120"},
    {"MEDIATYPE", "0"},
    {"NOSECUREDECODER", "false"},
    {"DECRYPTERPATH", "special://home/cdm"},
    {"overrides.ignore.screen.res.change", "false"},
    {"overrides.ignore.screen.res", "false"},
    {"debug.save.manifest", "false"},
    {"debug.save.license", "false"},
    {"debug.verbose", "false"},
};

void Log(const char* fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  std::fputs("[isa-host] ", stderr);
  std::vfprintf(stderr, fmt, ap);
  std::fputc('\n', stderr);
  va_end(ap);
}

char* Dup(const std::string& s)
{
  return strdup(s.c_str());
}

bool StartsWith(const std::string& s, const char* prefix)
{
  return s.rfind(prefix, 0) == 0;
}

std::string Lower(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

bool MakeDirs(const std::string& path)
{
  for (size_t i = 1; i <= path.size(); ++i)
  {
    if (i == path.size() || path[i] == '/')
    {
      const std::string part = path.substr(0, i);
      if (mkdir(part.c_str(), 0755) != 0 && errno != EEXIST)
        return false;
    }
  }
  return true;
}

std::string Translate(const std::string& path)
{
  struct Map
  {
    const char* prefix;
    const std::string* base;
  };
  const Map maps[] = {
      {"special://xbmcbinaddons/inputstream.adaptive", &g_addonDir},
      {"special://xbmcaltbinaddons/inputstream.adaptive", &g_addonDir},
      {"special://home/addons/inputstream.adaptive", &g_addonDir},
      {"special://profile/addon_data/inputstream.adaptive", &g_userDir},
      {"special://home/", &g_userDir},
      {"special://profile/", &g_userDir},
      {"special://temp/", &g_userDir},
  };
  for (const Map& m : maps)
  {
    if (StartsWith(path, m.prefix))
    {
      std::string rest = path.substr(std::strlen(m.prefix));
      if (!rest.empty() && rest[0] != '/')
        rest = "/" + rest;
      return *m.base + rest;
    }
  }
  return path;
}

std::string Base64Decode(const std::string& in)
{
  static const std::string chars =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  int val = 0, bits = -8;
  for (unsigned char c : in)
  {
    const size_t p = chars.find(static_cast<char>(c));
    if (p == std::string::npos)
      continue;
    val = (val << 6) + static_cast<int>(p);
    bits += 6;
    if (bits >= 0)
    {
      out.push_back(static_cast<char>((val >> bits) & 0xFF));
      bits -= 8;
    }
  }
  return out;
}

/* ---- files: local paths and libcurl for http(s) ------------------------------------------- */

struct VfsFile
{
  // local
  FILE* fp = nullptr;
  // http
  std::string url;
  std::vector<std::string> headers;
  std::map<std::string, std::string> protocol;
  std::string body;
  size_t pos = 0;
  long status = 0;
  std::string statusLine;
  std::multimap<std::string, std::string> responseHeaders; // lower-case names
  std::string effectiveUrl;
  std::string contentType;
  double bytesPerSecond = 0;
};

size_t CurlWrite(char* ptr, size_t size, size_t n, void* user)
{
  static_cast<VfsFile*>(user)->body.append(ptr, size * n);
  return size * n;
}

size_t CurlHeader(char* ptr, size_t size, size_t n, void* user)
{
  auto* f = static_cast<VfsFile*>(user);
  std::string line(ptr, size * n);
  while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
    line.pop_back();
  if (StartsWith(line, "HTTP/"))
  {
    f->statusLine = line; // the last response wins (redirects)
    f->responseHeaders.clear();
  }
  else if (const size_t colon = line.find(':'); colon != std::string::npos)
  {
    std::string value = line.substr(colon + 1);
    value.erase(0, value.find_first_not_of(' '));
    f->responseHeaders.emplace(Lower(line.substr(0, colon)), value);
  }
  return size * n;
}

const std::atomic<bool>* g_abort = nullptr;
uint64_t (*g_loadedTo)(int forget) = nullptr; // isa-webos26.patch's own, as the ones below
void (*g_loading)(double part) = nullptr;
int (*g_videoLines)(int* out, int max) = nullptr;
void (*g_fixedQuality)(int on) = nullptr;
std::atomic<bool> g_refused{false};     // the add-on reported an error the user should see
std::atomic<bool> g_cdmNotReady{false}; // the TV's CDM did not start
int CurlProgress(void*, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
  if (g_loading && total > 0)
    g_loading(static_cast<double>(now) / total);
  // without the CDM this open is lost: the rest of it must not take its time
  return (g_abort && g_abort->load()) || g_cdmNotReady ? 1 : 0;
}

// The add-on sends the stream's headers, the session among them, to whatever host the manifest names.
bool TakesSession(const std::string& url)
{
  const size_t from = url.find("://");
  if (from == std::string::npos)
    return false;
  const std::string host = Lower(url.substr(from + 3, url.find_first_of("/:?#", from + 3) - from - 3));
  return StartsWith(url, "https://") && (host == "cavea.plus" || (host.size() > 11 && host.compare(host.size() - 11, 11, ".cavea.plus") == 0));
}

bool HttpPerform(VfsFile* f)
{
  CURL* c = curl_easy_init();
  if (!c)
    return false;
  curl_slist* list = nullptr;
  bool haveUa = false;
  const bool session = TakesSession(f->url);
  for (const std::string& h : f->headers)
  {
    if (!session && StartsWith(Lower(h), "cookie:"))
      continue;
    list = curl_slist_append(list, h.c_str());
    if (StartsWith(Lower(h), "user-agent:"))
      haveUa = true;
  }
  const auto opt = [f](const char* name) -> const std::string* {
    const auto it = f->protocol.find(name);
    return it == f->protocol.end() ? nullptr : &it->second;
  };
  curl_easy_setopt(c, CURLOPT_URL, f->url.c_str());
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, list);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, CurlProgress);
  curl_easy_setopt(c, CURLOPT_CAPATH, "/etc/ssl/certs");
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, CurlWrite);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
  curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, CurlHeader);
  curl_easy_setopt(c, CURLOPT_HEADERDATA, f);
  if (!haveUa)
    curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
  if (const std::string* v = opt("acceptencoding"))
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, *v == "all" ? "" : v->c_str());
  if (const std::string* v = opt("cookie"); v && session)
    curl_easy_setopt(c, CURLOPT_COOKIE, v->c_str());
  std::string post;
  if (const std::string* v = opt("postdata"))
  {
    post = Base64Decode(*v);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, post.data());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(post.size()));
  }
  if (const std::string* v = opt("customrequest"))
  {
    if (*v == "HEAD")
      curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    else
      curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, v->c_str());
  }

  const auto start = std::chrono::steady_clock::now();
  const CURLcode rc = curl_easy_perform(c);
  const double secs =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  if (secs > 0)
    f->bytesPerSecond = static_cast<double>(f->body.size()) / secs;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &f->status);
  char* eff = nullptr;
  if (curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff) == CURLE_OK && eff)
    f->effectiveUrl = eff;
  char* ct = nullptr;
  if (curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &ct) == CURLE_OK && ct)
    f->contentType = ct;
  curl_slist_free_all(list);
  curl_easy_cleanup(c);

  // Never log the URL's query or the headers: they can carry credentials.
  const std::string shown = f->url.substr(0, f->url.find('?'));
  if (rc != CURLE_OK)
  {
    Log("http %s: %s", shown.c_str(), curl_easy_strerror(rc));
    return false;
  }
  Log("http %ld %s (%zu B)", f->status, shown.c_str(), f->body.size());
  const std::string* fail = opt("failonerror");
  return f->status < 400 || (fail && *fail == "false");
}

/* ---- AddonToKodiFuncTable_Addon ----------------------------------------------------------- */

void free_string(const KODI_ADDON_BACKEND_HDL, char* str)
{
  free(str);
}

void free_string_array(const KODI_ADDON_BACKEND_HDL, char** arr, int n)
{
  if (!arr)
    return;
  for (int i = 0; i < n; ++i)
    free(arr[i]);
  free(arr);
}

// The add-on's debug lines include its properties (the Cookie header among them) and every segment address: only
// info and up are printed, with a line naming a cookie withheld and query strings cut.
void addon_log_msg(const KODI_ADDON_BACKEND_HDL, const int level, const char* msg)
{
  static const char* names[] = {"debug", "info", "warning", "error", "fatal"};
  if (level < ADDON_LOG_INFO || !msg)
    return;
  if (std::strstr(msg, "CDM initialization")) // cdm_adapter.cc: "failed or not started", "timed out"
    g_cdmNotReady = true;
  const char* name = level <= 4 ? names[level] : "?";
  if (strcasestr(msg, "cookie"))
  {
    std::fprintf(stderr, "[isa %s] (a line naming a cookie, withheld)\n", name);
    return;
  }
  std::string line(msg);
  for (size_t q = line.find('?'); q != std::string::npos; q = line.find('?', q + 1))
  {
    const size_t end = line.find_first_of(" \"'\n", q);
    line.erase(q + 1, (end == std::string::npos ? line.size() : end) - q - 1);
  }
  std::fprintf(stderr, "[isa %s] %s\n", name, line.c_str());
}

char* get_addon_path(const KODI_ADDON_BACKEND_HDL)
{
  return Dup(g_addonDir);
}

char* get_user_path(const KODI_ADDON_BACKEND_HDL)
{
  return Dup(g_userDir);
}

char* get_temp_path(const KODI_ADDON_BACKEND_HDL)
{
  return Dup(g_userDir + "/temp");
}

char* get_localized_string(const KODI_ADDON_BACKEND_HDL, long label)
{
  return Dup("inputstream.adaptive message " + std::to_string(label));
}

bool open_settings_dialog(const KODI_ADDON_BACKEND_HDL)
{
  return false;
}

bool is_setting_using_default(const KODI_ADDON_BACKEND_HDL, const char*)
{
  return true;
}

const std::string* Setting(const char* id)
{
  const auto it = SETTINGS.find(id);
  return it == SETTINGS.end() ? nullptr : &it->second;
}

bool get_setting_bool(const KODI_ADDON_BACKEND_HDL, const char* id, bool* value)
{
  const std::string* s = Setting(id);
  if (!s)
    return false;
  *value = *s == "true";
  return true;
}

bool get_setting_int(const KODI_ADDON_BACKEND_HDL, const char* id, int* value)
{
  const std::string* s = Setting(id);
  if (!s)
    return false;
  *value = std::atoi(s->c_str());
  return true;
}

bool get_setting_float(const KODI_ADDON_BACKEND_HDL, const char* id, float* value)
{
  const std::string* s = Setting(id);
  if (!s)
    return false;
  *value = std::strtof(s->c_str(), nullptr);
  return true;
}

bool get_setting_string(const KODI_ADDON_BACKEND_HDL, const char* id, char** value)
{
  const std::string* s = Setting(id);
  if (!s)
    return false;
  *value = Dup(*s);
  return true;
}

bool set_setting_bool(const KODI_ADDON_BACKEND_HDL, const char*, bool)
{
  return true;
}
bool set_setting_int(const KODI_ADDON_BACKEND_HDL, const char*, int)
{
  return true;
}
bool set_setting_float(const KODI_ADDON_BACKEND_HDL, const char*, float)
{
  return true;
}
bool set_setting_string(const KODI_ADDON_BACKEND_HDL, const char*, const char*)
{
  return true;
}

char* get_addon_info(const KODI_ADDON_BACKEND_HDL, const char* id)
{
  const std::string key = id ? id : "";
  if (key == "id")
    return Dup(ADDON_ID);
  if (key == "name")
    return Dup("InputStream Adaptive");
  if (key == "version")
    return Dup("22.3.24");
  if (key == "path")
    return Dup(g_addonDir);
  if (key == "profile")
    return Dup(g_userDir);
  return Dup("");
}

char* get_type_version(const KODI_ADDON_BACKEND_HDL, int type)
{
  return Dup(type == ADDON_INSTANCE_INPUTSTREAM ? INPUTSTREAM_API_VERSION : "0.0.0");
}

void* get_interface(const KODI_ADDON_BACKEND_HDL, const char*, const char*)
{
  return nullptr;
}

/* ---- kodi (general) ------------------------------------------------------------------------- */

char* unknown_to_utf8(void*, const char* source, bool* ret, bool)
{
  *ret = true;
  return Dup(source ? source : "");
}

char* get_language(void*, int, bool region)
{
  return Dup(region ? "en-us" : "en");
}

char* get_region(void*, const char*)
{
  return Dup("");
}

void get_free_mem(void*, long* freeMem, long* total, bool asBytes)
{
  *freeMem = asBytes ? 512L * 1024 * 1024 : 512;
  *total = asBytes ? 1024L * 1024 * 1024 : 1024;
}

void kodi_version(void*, char** name, int* major, int* minor, char** rev, char** tag, char** tagv)
{
  *name = Dup("Kodi");
  *major = 22;
  *minor = 0;
  *rev = Dup("cavea-native");
  *tag = Dup("stable");
  *tagv = Dup("");
}

/* ---- filesystem --------------------------------------------------------------------------- */

bool create_directory(void*, const char* path)
{
  return MakeDirs(Translate(path));
}

bool directory_exists(void*, const char* path)
{
  struct stat st{};
  return stat(Translate(path).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool remove_directory(void*, const char* path)
{
  return rmdir(Translate(path).c_str()) == 0;
}

bool remove_directory_recursive(void*, const char* path)
{
  return rmdir(Translate(path).c_str()) == 0;
}

bool get_directory(void*, const char* path, const char*, VFSDirEntry** items, unsigned int* count)
{
  const std::string dir = Translate(path);
  DIR* d = opendir(dir.c_str());
  *items = nullptr;
  *count = 0;
  if (!d)
    return false;
  std::vector<VFSDirEntry> out;
  while (dirent* e = readdir(d))
  {
    if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, ".."))
      continue;
    const std::string full = dir + "/" + e->d_name;
    struct stat st{};
    stat(full.c_str(), &st);
    VFSDirEntry v{};
    v.label = Dup(e->d_name);
    v.title = Dup(e->d_name);
    v.path = Dup(full + (S_ISDIR(st.st_mode) ? "/" : ""));
    v.folder = S_ISDIR(st.st_mode);
    v.size = static_cast<uint64_t>(st.st_size);
    v.date_time = st.st_mtime;
    out.push_back(v);
  }
  closedir(d);
  *items = static_cast<VFSDirEntry*>(calloc(out.size() + 1, sizeof(VFSDirEntry)));
  std::copy(out.begin(), out.end(), *items);
  *count = static_cast<unsigned int>(out.size());
  return true;
}

void free_directory(void*, VFSDirEntry* items, unsigned int count)
{
  for (unsigned int i = 0; i < count; ++i)
  {
    free(items[i].label);
    free(items[i].title);
    free(items[i].path);
  }
  free(items);
}

bool file_exists(void*, const char* path, bool)
{
  struct stat st{};
  return stat(Translate(path).c_str(), &st) == 0;
}

bool delete_file(void*, const char* path)
{
  return unlink(Translate(path).c_str()) == 0;
}

char* translate_special_protocol(void*, const char* source)
{
  return Dup(Translate(source ? source : ""));
}

bool get_cookies(void*, const char*, char** cookies)
{
  *cookies = nullptr;
  return false;
}

void* open_file(void*, const char* filename, unsigned int)
{
  const std::string path = Translate(filename);
  if (StartsWith(path, "http://") || StartsWith(path, "https://"))
  {
    auto* f = new VfsFile;
    f->url = path;
    if (!HttpPerform(f))
    {
      delete f;
      return nullptr;
    }
    return f;
  }
  FILE* fp = std::fopen(path.c_str(), "rb");
  if (!fp)
    return nullptr;
  auto* f = new VfsFile;
  f->fp = fp;
  return f;
}

void* open_file_for_write(void*, const char* filename, bool overwrite)
{
  const std::string path = Translate(filename);
  FILE* fp = std::fopen(path.c_str(), overwrite ? "wb" : "ab");
  if (!fp)
    return nullptr;
  auto* f = new VfsFile;
  f->fp = fp;
  return f;
}

ssize_t read_file(void*, void* file, void* ptr, size_t size)
{
  auto* f = static_cast<VfsFile*>(file);
  if (f->fp)
    return static_cast<ssize_t>(std::fread(ptr, 1, size, f->fp));
  const size_t n = std::min(size, f->body.size() - f->pos);
  std::memcpy(ptr, f->body.data() + f->pos, n);
  f->pos += n;
  return static_cast<ssize_t>(n);
}

ssize_t write_file(void*, void* file, const void* ptr, size_t size)
{
  auto* f = static_cast<VfsFile*>(file);
  return f->fp ? static_cast<ssize_t>(std::fwrite(ptr, 1, size, f->fp)) : -1;
}

void flush_file(void*, void* file)
{
  if (auto* f = static_cast<VfsFile*>(file); f->fp)
    std::fflush(f->fp);
}

int64_t seek_file(void*, void* file, int64_t position, int whence)
{
  auto* f = static_cast<VfsFile*>(file);
  if (f->fp)
    return std::fseek(f->fp, position, whence) == 0 ? std::ftell(f->fp) : -1;
  int64_t base = whence == SEEK_CUR ? static_cast<int64_t>(f->pos)
                 : whence == SEEK_END ? static_cast<int64_t>(f->body.size())
                                      : 0;
  const int64_t target = base + position;
  if (target < 0 || target > static_cast<int64_t>(f->body.size()))
    return -1;
  f->pos = static_cast<size_t>(target);
  return target;
}

int64_t get_file_position(void*, void* file)
{
  auto* f = static_cast<VfsFile*>(file);
  return f->fp ? std::ftell(f->fp) : static_cast<int64_t>(f->pos);
}

int64_t get_file_length(void*, void* file)
{
  auto* f = static_cast<VfsFile*>(file);
  if (!f->fp)
    return static_cast<int64_t>(f->body.size());
  const long cur = std::ftell(f->fp);
  std::fseek(f->fp, 0, SEEK_END);
  const long len = std::ftell(f->fp);
  std::fseek(f->fp, cur, SEEK_SET);
  return len;
}

double get_file_download_speed(void*, void* file)
{
  return static_cast<VfsFile*>(file)->bytesPerSecond;
}

void close_file(void*, void* file)
{
  auto* f = static_cast<VfsFile*>(file);
  if (f->fp)
    std::fclose(f->fp);
  delete f;
}

int get_file_chunk_size(void*, void*)
{
  return 0;
}

bool io_control_get_seek_possible(void*, void*)
{
  return true;
}

char** get_property_values(void*, void* file, int type, const char* name, int* numValues)
{
  auto* f = static_cast<VfsFile*>(file);
  std::vector<std::string> values;
  switch (type)
  {
    case ADDON_FILE_PROPERTY_RESPONSE_PROTOCOL:
      values.push_back(f->statusLine);
      break;
    case ADDON_FILE_PROPERTY_RESPONSE_HEADER:
    {
      const auto range = f->responseHeaders.equal_range(Lower(name ? name : ""));
      for (auto it = range.first; it != range.second; ++it)
        values.push_back(it->second);
      break;
    }
    case ADDON_FILE_PROPERTY_CONTENT_TYPE:
    case ADDON_FILE_PROPERTY_MIME_TYPE:
      values.push_back(f->contentType.substr(0, f->contentType.find(';')));
      break;
    case ADDON_FILE_PROPERTY_EFFECTIVE_URL:
      values.push_back(f->effectiveUrl.empty() ? f->url : f->effectiveUrl);
      break;
    default:
      break;
  }
  *numValues = static_cast<int>(values.size());
  if (values.empty())
    return nullptr;
  auto** out = static_cast<char**>(calloc(values.size(), sizeof(char*)));
  for (size_t i = 0; i < values.size(); ++i)
    out[i] = Dup(values[i]);
  return out;
}

void* curl_create(void*, const char* url)
{
  auto* f = new VfsFile;
  f->url = url ? url : "";
  return f;
}

bool curl_add_option(void*, void* file, int type, const char* name, const char* value)
{
  auto* f = static_cast<VfsFile*>(file);
  const std::string n = name ? name : "", v = value ? value : "";
  if (type == ADDON_CURL_OPTION_HEADER)
    f->headers.push_back(n + ": " + v);
  else if (type == ADDON_CURL_OPTION_PROTOCOL)
    f->protocol[n] = v;
  return true;
}

bool curl_open(void*, void* file, unsigned int)
{
  return HttpPerform(static_cast<VfsFile*>(file));
}

/* ---- network, gui ------------------------------------------------------------------------- */

char* get_user_agent(void*)
{
  return Dup(USER_AGENT);
}

char* url_encode(void*, const char* url)
{
  char* e = curl_easy_escape(nullptr, url ? url : "", 0);
  char* out = Dup(e ? e : "");
  curl_free(e);
  return out;
}

int screen_height(KODI_HANDLE)
{
  return 1080;
}
int screen_width(KODI_HANDLE)
{
  return 1920;
}
AdjustRefreshRateStatus adjust_refresh_rate_status(KODI_HANDLE)
{
  return ADJUST_REFRESHRATE_STATUS_OFF;
}

void dialog_ok_single(KODI_HANDLE, const char* heading, const char* text)
{
  g_refused = true;
  Log("dialog: %s: %s", heading ? heading : "", text ? text : "");
}

void dialog_ok_lines(KODI_HANDLE, const char* heading, const char* a, const char* b, const char* c)
{
  g_refused = true;
  Log("dialog: %s: %s %s %s", heading ? heading : "", a ? a : "", b ? b : "", c ? c : "");
}

int dialog_select(KODI_HANDLE, const char*, const char*[], unsigned int, int selected, unsigned int)
{
  return selected;
}

/* ---- instance settings (ISA reads none, but the table must exist) ------------------------- */

char* instance_user_path(const KODI_ADDON_INSTANCE_BACKEND_HDL)
{
  return Dup(g_userDir);
}
bool instance_using_default(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*)
{
  return true;
}
bool instance_get_bool(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, bool*)
{
  return false;
}
bool instance_get_int(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, int*)
{
  return false;
}
bool instance_get_float(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, float*)
{
  return false;
}
bool instance_get_string(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, char**)
{
  return false;
}
bool instance_set_bool(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, bool)
{
  return true;
}
bool instance_set_int(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, int)
{
  return true;
}
bool instance_set_float(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, float)
{
  return true;
}
bool instance_set_string(const KODI_ADDON_INSTANCE_BACKEND_HDL, const char*, const char*)
{
  return true;
}

/* ---- demux packets (Kodi: CDVDDemuxUtils) ------------------------------------------------- */

DEMUX_PACKET* allocate_demux_packet(void*, int size)
{
  auto* p = static_cast<DEMUX_PACKET*>(calloc(1, sizeof(DEMUX_PACKET)));
  if (size > 0)
  {
    p->pData = static_cast<uint8_t*>(aligned_alloc(16, ((size + PACKET_PADDING + 15) / 16) * 16));
    if (!p->pData)
    {
      free(p);
      return nullptr;
    }
    std::memset(p->pData + size, 0, PACKET_PADDING);
  }
  return p;
}

DEMUX_PACKET* allocate_encrypted_demux_packet(void* inst, unsigned int size, unsigned int subsamples)
{
  DEMUX_PACKET* p = allocate_demux_packet(inst, static_cast<int>(size));
  if (p && subsamples > 0)
  {
    auto* ci = static_cast<DEMUX_CRYPTO_INFO*>(calloc(1, sizeof(DEMUX_CRYPTO_INFO)));
    ci->numSubSamples = static_cast<uint16_t>(subsamples);
    ci->clearBytes = static_cast<uint16_t*>(calloc(subsamples, sizeof(uint16_t)));
    ci->cipherBytes = static_cast<uint32_t*>(calloc(subsamples, sizeof(uint32_t)));
    p->cryptoInfo = ci;
  }
  return p;
}

void free_demux_packet(void*, DEMUX_PACKET* p)
{
  IsaHost::Free(p);
}

/* ---- the tables ----------------------------------------------------------------------------- */

AddonToKodiFuncTable_kodi_addon g_kodiAddon{};
AddonToKodiFuncTable_kodi g_kodi{};
AddonToKodiFuncTable_kodi_filesystem g_fs{};
AddonToKodiFuncTable_kodi_network g_net{};
AddonToKodiFuncTable_kodi_gui_general g_guiGeneral{};
AddonToKodiFuncTable_kodi_gui_dialogOK g_dialogOk{};
AddonToKodiFuncTable_kodi_gui_dialogSelect g_dialogSelect{};
AddonToKodiFuncTable_kodi_gui g_gui{};
AddonToKodiFuncTable_Addon g_toKodi{};
KodiToAddonFuncTable_Addon g_toAddon{};
AddonGlobalInterface g_iface{};

KODI_ADDON_INSTANCE_FUNC_CB g_instanceCb{};
KODI_ADDON_INSTANCE_INFO g_instanceInfo{};
KODI_ADDON_INSTANCE_FUNC g_instanceFunc{}; // filled by the add-on
KODI_ADDON_INSTANCE_STRUCT g_instance{};
AddonProps_InputStream g_props{};
AddonToKodiFuncTable_InputStream g_isToKodi{};
KodiToAddonFuncTable_InputStream g_isToAddon{};
AddonInstance_InputStream g_inputstream{};

void BuildTables()
{
  g_kodiAddon.get_addon_path = get_addon_path;
  g_kodiAddon.get_lib_path = get_addon_path;
  g_kodiAddon.get_user_path = get_user_path;
  g_kodiAddon.get_temp_path = get_temp_path;
  g_kodiAddon.get_localized_string = get_localized_string;
  g_kodiAddon.open_settings_dialog = open_settings_dialog;
  g_kodiAddon.is_setting_using_default = is_setting_using_default;
  g_kodiAddon.get_setting_bool = get_setting_bool;
  g_kodiAddon.get_setting_int = get_setting_int;
  g_kodiAddon.get_setting_float = get_setting_float;
  g_kodiAddon.get_setting_string = get_setting_string;
  g_kodiAddon.set_setting_bool = set_setting_bool;
  g_kodiAddon.set_setting_int = set_setting_int;
  g_kodiAddon.set_setting_float = set_setting_float;
  g_kodiAddon.set_setting_string = set_setting_string;
  g_kodiAddon.get_addon_info = get_addon_info;
  g_kodiAddon.get_type_version = get_type_version;
  g_kodiAddon.get_interface = get_interface;

  g_kodi.unknown_to_utf8 = unknown_to_utf8;
  g_kodi.get_language = get_language;
  g_kodi.get_region = get_region;
  g_kodi.get_free_mem = get_free_mem;
  g_kodi.kodi_version = kodi_version;

  g_fs.create_directory = create_directory;
  g_fs.remove_directory = remove_directory;
  g_fs.remove_directory_recursive = remove_directory_recursive;
  g_fs.directory_exists = directory_exists;
  g_fs.get_directory = get_directory;
  g_fs.free_directory = free_directory;
  g_fs.file_exists = file_exists;
  g_fs.delete_file = delete_file;
  g_fs.translate_special_protocol = translate_special_protocol;
  g_fs.get_cookies = get_cookies;
  g_fs.open_file = open_file;
  g_fs.open_file_for_write = open_file_for_write;
  g_fs.read_file = read_file;
  g_fs.write_file = write_file;
  g_fs.flush_file = flush_file;
  g_fs.seek_file = seek_file;
  g_fs.get_file_position = get_file_position;
  g_fs.get_file_length = get_file_length;
  g_fs.get_file_download_speed = get_file_download_speed;
  g_fs.close_file = close_file;
  g_fs.get_file_chunk_size = get_file_chunk_size;
  g_fs.io_control_get_seek_possible = io_control_get_seek_possible;
  g_fs.get_property_values = get_property_values;
  g_fs.curl_create = curl_create;
  g_fs.curl_add_option = curl_add_option;
  g_fs.curl_open = curl_open;

  g_net.get_user_agent = get_user_agent;
  g_net.url_encode = url_encode;

  g_guiGeneral.get_screen_height = screen_height;
  g_guiGeneral.get_screen_width = screen_width;
  g_guiGeneral.get_adjust_refresh_rate_status = adjust_refresh_rate_status;
  g_dialogOk.show_and_get_input_single_text = dialog_ok_single;
  g_dialogOk.show_and_get_input_line_text = dialog_ok_lines;
  g_dialogSelect.open = dialog_select;
  g_gui.general = &g_guiGeneral;
  g_gui.dialogOK = &g_dialogOk;
  g_gui.dialogSelect = &g_dialogSelect;

  g_toKodi.kodiBase = &g_iface;
  g_toKodi.free_string = free_string;
  g_toKodi.free_string_array = free_string_array;
  g_toKodi.addon_log_msg = addon_log_msg;
  g_toKodi.kodi = &g_kodi;
  g_toKodi.kodi_addon = &g_kodiAddon;
  g_toKodi.kodi_filesystem = &g_fs;
  g_toKodi.kodi_gui = &g_gui;
  g_toKodi.kodi_network = &g_net;

  g_instanceCb.get_instance_user_path = instance_user_path;
  g_instanceCb.is_instance_setting_using_default = instance_using_default;
  g_instanceCb.get_instance_setting_bool = instance_get_bool;
  g_instanceCb.get_instance_setting_int = instance_get_int;
  g_instanceCb.get_instance_setting_float = instance_get_float;
  g_instanceCb.get_instance_setting_string = instance_get_string;
  g_instanceCb.set_instance_setting_bool = instance_set_bool;
  g_instanceCb.set_instance_setting_int = instance_set_int;
  g_instanceCb.set_instance_setting_float = instance_set_float;
  g_instanceCb.set_instance_setting_string = instance_set_string;

  g_instanceInfo.type = ADDON_INSTANCE_INPUTSTREAM;
  g_instanceInfo.number = 0;
  g_instanceInfo.id = "cavea-isa-1";
  g_instanceInfo.version = INPUTSTREAM_API_VERSION;
  g_instanceInfo.kodi = &g_instance;
  g_instanceInfo.parent = nullptr;
  g_instanceInfo.first_instance = true;
  g_instanceInfo.functions = &g_instanceCb;

  g_isToKodi.kodiInstance = &g_inputstream;
  g_isToKodi.allocate_demux_packet = allocate_demux_packet;
  g_isToKodi.allocate_encrypted_demux_packet = allocate_encrypted_demux_packet;
  g_isToKodi.free_demux_packet = free_demux_packet;
  g_inputstream.props = &g_props;
  g_inputstream.toKodi = &g_isToKodi;
  g_inputstream.toAddon = &g_isToAddon;

  g_instance.info = &g_instanceInfo;
  g_instance.functions = &g_instanceFunc;
  g_instance.inputstream = &g_inputstream;

  g_iface.firstKodiInstance = &g_instance;
  g_iface.toKodi = &g_toKodi;
  g_iface.toAddon = &g_toAddon;
}

KODI_HANDLE TransferStream(KODI_HANDLE handle, int streamId, INPUTSTREAM_INFO* info)
{
  auto* out = static_cast<IsaStream*>(handle);
  out->id = streamId;
  out->type = info->m_streamType;
  out->codec = info->m_codecName;
  out->profile = info->m_codecProfile;
  out->width = info->m_Width;
  out->height = info->m_Height;
  out->fpsRate = info->m_FpsRate;
  out->fpsScale = info->m_FpsScale;
  out->channels = info->m_Channels;
  out->sampleRate = info->m_SampleRate;
  if (info->m_ExtraData && info->m_ExtraSize)
    out->extraData.assign(info->m_ExtraData, info->m_ExtraData + info->m_ExtraSize);
  out->keySystem = info->m_cryptoSession.keySystem;
  out->encrypted = info->m_cryptoSession.keySystem != STREAM_CRYPTO_KEY_SYSTEM_NONE;
  out->language = info->m_language;
  return out;
}
} // namespace

void IsaSetAbortFlag(const std::atomic<bool>* flag) { g_abort = flag; }
int IsaVideoLines(int* out, int max) { return g_videoLines ? g_videoLines(out, max) : 0; }

IsaHost::~IsaHost()
{
  Close();
}

bool IsaHost::Load(const std::string& addonDir, const std::string& userDir)
{
  g_addonDir = addonDir;
  g_userDir = userDir;
  g_refused = g_cdmNotReady = false;
  MakeDirs(userDir + "/temp");
  curl_global_init(CURL_GLOBAL_DEFAULT);
  BuildTables();

  const std::string lib = addonDir + "/inputstream.adaptive.so";
  Log("loading %s", lib.c_str());
  m_lib = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!m_lib)
  {
    Log("dlopen %s: %s", lib.c_str(), dlerror());
    return false;
  }
  using CreateFn = ADDON_STATUS (*)(KODI_HANDLE);
  auto create = reinterpret_cast<CreateFn>(dlsym(m_lib, "ADDON_Create"));
  if (!create)
  {
    Log("ADDON_Create missing");
    return false;
  }
  g_loadedTo = reinterpret_cast<uint64_t (*)(int)>(dlsym(m_lib, "isa_loaded_to"));
  g_loading = reinterpret_cast<void (*)(double)>(dlsym(m_lib, "isa_loading"));
  g_videoLines = reinterpret_cast<int (*)(int*, int)>(dlsym(m_lib, "isa_video_lines"));
  g_fixedQuality = reinterpret_cast<void (*)(int)>(dlsym(m_lib, "isa_fixed_quality"));
  ForgetLoaded();
  Log("ADDON_Create");
  ADDON_STATUS status = create(&g_iface);
  if (status == ADDON_STATUS_OK && g_toAddon.create)
    status = g_toAddon.create(&g_instance, &g_iface.addonBase);
  if (status != ADDON_STATUS_OK)
  {
    Log("add-on create failed: %d", status);
    return false;
  }
  m_addonBase = g_iface.addonBase;
  if (!g_toAddon.create_instance ||
      g_toAddon.create_instance(m_addonBase, &g_instance) != ADDON_STATUS_OK ||
      !g_isToAddon.open)
  {
    Log("inputstream instance creation failed");
    return false;
  }
  return true;
}

bool IsaHost::Open(const std::string& url,
                   const std::string& mimeType,
                   const std::map<std::string, std::string>& props,
                   const std::string& audioLang,
                   int maxHeight)
{
  INPUTSTREAM_PROPERTY p{};
  p.m_strURL = url.c_str();
  p.m_mimeType = mimeType.c_str();
  for (const auto& [key, value] : props)
  {
    if (p.m_nCountInfoValues >= STREAM_MAX_PROPERTY_COUNT)
      break;
    p.m_ListItemProperties[p.m_nCountInfoValues].m_strKey = key.c_str();
    p.m_ListItemProperties[p.m_nCountInfoValues].m_strValue = value.c_str();
    ++p.m_nCountInfoValues;
  }
  p.m_libFolder = g_addonDir.c_str();
  p.m_profileFolder = g_userDir.c_str();

  // the add-on takes no picture larger than the screen
  const unsigned int h = maxHeight > 0 ? maxHeight : 1080, w = h * 16 / 9;
  if (g_fixedQuality) // (one the user chose stays, as on the website: Auto follows the connection)
    g_fixedQuality(maxHeight > 0);
  if (g_isToAddon.set_video_resolution)
    g_isToAddon.set_video_resolution(&g_inputstream, w, h, w, h);
  Log("open");
  if (!g_isToAddon.open(&g_inputstream, &p))
  {
    Log("open failed");
    return false;
  }
  m_opened = true;

  INPUTSTREAM_CAPABILITIES caps{};
  g_isToAddon.get_capabilities(&g_inputstream, &caps);
  if (!(caps.m_mask & INPUTSTREAM_SUPPORTS_IDEMUX))
  {
    Log("add-on does not demux");
    return false;
  }

  INPUTSTREAM_IDS ids{};
  if (!g_isToAddon.get_stream_ids(&g_inputstream, &ids))
    return false;
  // get_stream passes the info to transfer_stream with toKodi->kodiInstance as the handle: point
  // that at the stream being filled for the duration of the call.
  for (unsigned int i = 0; i < ids.m_streamCount; ++i)
  {
    const int id = static_cast<int>(ids.m_streamIds[i]);
    INPUTSTREAM_INFO info{};
    KODI_HANDLE handle = nullptr;
    static IsaStream scratch;
    scratch = IsaStream{};
    g_isToKodi.kodiInstance = &scratch;
    const bool ok = g_isToAddon.get_stream(&g_inputstream, id, &info, &handle, TransferStream);
    g_isToKodi.kodiInstance = &g_inputstream;
    if (!ok)
      continue;
    if (scratch.type == INPUTSTREAM_TYPE_VIDEO && m_streams.empty())
      m_streams.push_back(scratch);
    else if (scratch.type == INPUTSTREAM_TYPE_AUDIO)
      m_audios.push_back(scratch);
    else if (scratch.type == INPUTSTREAM_TYPE_SUBTITLE)
      m_subtitles.push_back(scratch);
  }
  const bool haveVideo = !m_streams.empty();
  if (!m_audios.empty())
  {
    const IsaStream* pick = nullptr;
    for (const std::string& want : {audioLang, std::string("ka")})
      for (const IsaStream& a : m_audios)
        if (!pick && !want.empty() && a.language == want)
          pick = &a;
    m_streams.push_back(pick ? *pick : m_audios.front());
  }
  for (const IsaStream& s : m_streams)
  {
    g_isToAddon.enable_stream(&g_inputstream, s.id, true);
    g_isToAddon.open_stream(&g_inputstream, s.id);
  }
  RefreshStreams();
  return haveVideo;
}

void IsaHost::ReopenStreams()
{
  for (const IsaStream& s : m_streams)
    g_isToAddon.open_stream(&g_inputstream, s.id);
}

// The crypto session and codec data are only known once a stream is open, and change with the
// representation; Kodi re-reads them on the add-on's stream-change packet.
void IsaHost::RefreshStreams()
{
  for (IsaStream& s : m_streams)
  {
    static IsaStream scratch;
    scratch = IsaStream{};
    INPUTSTREAM_INFO info{};
    KODI_HANDLE handle = nullptr;
    g_isToKodi.kodiInstance = &scratch;
    if (g_isToAddon.get_stream(&g_inputstream, s.id, &info, &handle, TransferStream) &&
        scratch.type == s.type)
      s = scratch;
    g_isToKodi.kodiInstance = &g_inputstream;
  }
  for (const IsaStream& s : m_streams)
  {
    Log("stream %d: %s %s %ux%u %u/%u ch=%u rate=%u extra=%zu %s", s.id,
        s.type == INPUTSTREAM_TYPE_VIDEO ? "video" : "audio", s.codec.c_str(), s.width, s.height,
        s.fpsRate, s.fpsScale, s.channels, s.sampleRate, s.extraData.size(),
        s.encrypted ? "encrypted" : "clear");
  }
}

bool IsaHost::SwitchAudio(int id)
{
  for (IsaStream& s : m_streams)
  {
    if (s.type != INPUTSTREAM_TYPE_AUDIO)
      continue;
    // (true: the stream's own info is new, which an encrypted one's always is; a clear one's false tells nothing)
    if (!g_isToAddon.open_stream(&g_inputstream, id) && s.encrypted)
      return false;
    g_isToAddon.enable_stream(&g_inputstream, s.id, false);
    s.id = id;
    RefreshStreams();
    return true;
  }
  return false;
}

void IsaHost::OpenSubtitle(int id)
{
  g_isToAddon.open_stream(&g_inputstream, id);
}

void IsaHost::CloseSubtitle(int id)
{
  g_isToAddon.enable_stream(&g_inputstream, id, false);
}

bool IsaHost::Refused() const { return g_refused; }
bool IsaHost::CdmNotReady() const { return g_cdmNotReady; }

DEMUX_PACKET* IsaHost::Read()
{
  return m_opened ? g_isToAddon.demux_read(&g_inputstream) : nullptr;
}

void IsaHost::Free(DEMUX_PACKET* p)
{
  if (!p)
    return;
  free(p->pData);
  if (p->cryptoInfo)
  {
    free(p->cryptoInfo->clearBytes);
    free(p->cryptoInfo->cipherBytes);
    free(p->cryptoInfo);
  }
  free(p);
}

int IsaHost::TotalTimeMs()
{
  return m_opened && g_isToAddon.get_total_time ? g_isToAddon.get_total_time(&g_inputstream) : 0;
}

double IsaHost::LoadedTo() const { return g_loadedTo ? g_loadedTo(0) / 1e6 : 0; }
void IsaHost::ForgetLoaded()
{
  if (g_loadedTo)
    g_loadedTo(1);
}

bool IsaHost::SeekTime(double seconds)
{
  // pos_time is the seek: the add-on's demux_seek_time does nothing and answers true.
  return m_opened && g_isToAddon.pos_time &&
         g_isToAddon.pos_time(&g_inputstream, static_cast<int>(seconds * 1000.0));
}

void IsaHost::Close()
{
  if (m_opened && g_isToAddon.close)
    g_isToAddon.close(&g_inputstream);
  m_opened = false;
  if (m_addonBase && g_toAddon.destroy_instance)
    g_toAddon.destroy_instance(m_addonBase, &g_instance);
  if (m_addonBase && g_toAddon.destroy)
    g_toAddon.destroy(m_addonBase);
  m_addonBase = nullptr;
  m_streams.clear();
  // The add-on's threads and static destructors may still run: keep the library mapped.
}
