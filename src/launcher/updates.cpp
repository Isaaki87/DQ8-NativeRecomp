// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/updates.hpp"
#include "launcher/process.hpp"
#include "util/files.hpp"
#include "util/sha256.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>

#define NOMINMAX
#include <windows.h>
#include <winhttp.h>

namespace alchemy::launcher {
namespace fs = std::filesystem;
namespace {
// JSON, lo justo para leer una publicación.
struct Json {
    enum class Type { null, boolean, number, text, list, object } type = Type::null;
    std::string text;  // también los números, tal cual
    std::vector<Json> list;
    std::map<std::string, Json> object;
    const Json *get(const char *k) const { const auto i = object.find(k); return i == object.end() ? nullptr : &i->second; }
    std::string string(const char *k) const { const auto *j = get(k); return j && j->type == Type::text ? j->text : ""; }
};
class Reader {
public:
    explicit Reader(std::string_view s) : s_(s) {}
    Json read() {
        Json j = value(0);
        space();
        if (at_ != s_.size()) bad();
        return j;
    }
private:
    [[noreturn]] static void bad() { throw std::runtime_error("respuesta con un formato desconocido"); }
    void space() { while (at_ < s_.size() && std::strchr(" \t\r\n", s_[at_])) ++at_; }
    char peek() { space(); return at_ < s_.size() ? s_[at_] : '\0'; }
    void take(char c) { if (peek() != c) bad(); ++at_; }
    std::string text() {
        take('"');
        std::string o;
        for (;;) {
            if (at_ >= s_.size()) bad();
            char c = s_[at_++];
            if (c == '"') return o;
            if (c != '\\') { o += c; continue; }
            if (at_ >= s_.size()) bad();
            c = s_[at_++];
            if (c != 'u') { o += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' || c == 'b' || c == 'f' ? ' ' : c; continue; }
            unsigned v = hex();
            if (v >= 0xD800 && v < 0xDC00 && s_.substr(at_, 2) == "\\u") at_ += 2, v = 0x10000 + ((v - 0xD800) << 10) + (hex() - 0xDC00);
            if (v < 0x80) o += static_cast<char>(v);
            else if (v < 0x800) o += static_cast<char>(0xC0 | v >> 6), o += static_cast<char>(0x80 | (v & 63));
            else if (v < 0x10000) o += static_cast<char>(0xE0 | v >> 12), o += static_cast<char>(0x80 | (v >> 6 & 63)), o += static_cast<char>(0x80 | (v & 63));
            else o += static_cast<char>(0xF0 | (v >> 18 & 7)), o += static_cast<char>(0x80 | (v >> 12 & 63)), o += static_cast<char>(0x80 | (v >> 6 & 63)), o += static_cast<char>(0x80 | (v & 63));
        }
    }
    unsigned hex() {
        unsigned v = 0;
        if (at_ + 4 > s_.size() || std::from_chars(s_.data() + at_, s_.data() + at_ + 4, v, 16).ptr != s_.data() + at_ + 4) bad();
        at_ += 4;
        return v;
    }
    Json value(int depth) {
        if (depth > 32) bad();
        Json j;
        const char c = peek();
        if (c == '"') j.type = Json::Type::text, j.text = text();
        else if (c == '{') {
            j.type = Json::Type::object, ++at_;
            if (peek() == '}') return ++at_, j;
            for (;;) {
                space();
                std::string k = text();
                take(':'), j.object[std::move(k)] = value(depth + 1);
                if (peek() == '}') return ++at_, j;
                take(',');
            }
        } else if (c == '[') {
            j.type = Json::Type::list, ++at_;
            if (peek() == ']') return ++at_, j;
            for (;;) {
                j.list.push_back(value(depth + 1));
                if (peek() == ']') return ++at_, j;
                take(',');
            }
        } else {
            const auto from = at_;
            while (at_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[at_])) || std::strchr("+-.", s_[at_]))) ++at_;
            if (at_ == from) bad();
            j.text = s_.substr(from, at_ - from), j.type = j.text == "null" ? Json::Type::null : j.text == "true" || j.text == "false" ? Json::Type::boolean : Json::Type::number;
        }
        return j;
    }
    std::string_view s_;
    std::size_t at_ = 0;
};

struct Handle {
    HINTERNET h = nullptr;
    Handle(HINTERNET x) : h(x) {}
    ~Handle() { if (h) WinHttpCloseHandle(h); }
    Handle(const Handle &) = delete;
    operator HINTERNET() const { return h; }
};
bool web(const std::string &a) { return a.starts_with("https://") || a.starts_with("http://"); }

// `take` recibe cada trozo; falso, se corta. Solo HTTPS, salvo un servidor de este mismo equipo.
void fetch(const std::string &address, std::uint64_t most, const std::function<bool(const char *, std::size_t)> &take) {
    if (!web(address)) {  // un fichero de este equipo
        std::ifstream f(util::from_utf8(address), std::ios::binary);
        if (!f) throw std::runtime_error("no se puede leer " + address);
        std::vector<char> b(1u << 20);
        while (f.read(b.data(), static_cast<std::streamsize>(b.size())), f.gcount() > 0) if (!take(b.data(), static_cast<std::size_t>(f.gcount()))) return;
        return;
    }
    const std::wstring wide = util::from_utf8(address).wstring();
    URL_COMPONENTS u{};
    wchar_t host[256] = L"", path[4096] = L"";
    u.dwStructSize = sizeof u, u.lpszHostName = host, u.dwHostNameLength = 256, u.lpszUrlPath = path, u.dwUrlPathLength = 4096;
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &u)) throw std::runtime_error("direccion no valida");
    const bool secure = u.nScheme == INTERNET_SCHEME_HTTPS;
    if (!secure && std::wstring(host) != L"127.0.0.1" && std::wstring(host) != L"localhost") throw std::runtime_error("la direccion no es segura");
    const auto fail = [](const char *what) { throw std::runtime_error(std::string(what) + " (" + std::to_string(GetLastError()) + ")"); };
    const Handle session(WinHttpOpen(L"DQ8-Native-Recomp", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    if (!session) fail("sin red");
    WinHttpSetTimeouts(session, 5000, 5000, 10000, 15000);
    const Handle connection(WinHttpConnect(session, host, u.nPort, 0));
    const Handle request(connection ? WinHttpOpenRequest(connection, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0) : nullptr);
    if (!request || !WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request, nullptr)) fail("sin respuesta");
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
    if (status != 200) throw std::runtime_error("el servidor ha respondido " + std::to_string(status));
    std::vector<char> b(256u << 10);
    for (std::uint64_t all = 0;;) {
        DWORD n = 0;
        if (!WinHttpReadData(request, b.data(), static_cast<DWORD>(b.size()), &n)) fail("descarga cortada");
        if (!n) return;
        if ((all += n) > most) throw std::runtime_error("la respuesta es demasiado grande");
        if (!take(b.data(), n)) return;
    }
}

std::string tag_value(const std::string &line, const std::string &key) {
    const auto at = line.find(key + "=");
    if (at == std::string::npos) return {};
    const auto from = at + key.size() + 1;
    return line.substr(from, line.find_first_of(" \r\n", from) - from);
}

// La marca de lo que se está haciendo: «fase versión». Se escribe antes de cada paso y es lo que permite deshacerlo.
std::pair<std::string, std::string> mark(const fs::path &folder) {
    std::ifstream f(folder / "estado.txt");
    std::string a, b;
    f >> a >> b;
    return {a, b};
}
void mark(const fs::path &folder, const std::string &phase, const std::string &version) {
    const std::string s = phase + " " + version + "\n";
    util::write_atomic(folder / "estado.txt", {reinterpret_cast<const std::uint8_t *>(s.data()), s.size()}, util::Overwrite::yes);
}
std::vector<fs::path> names(const fs::path &folder) {
    std::vector<fs::path> v;
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(folder, ec)) v.push_back(e.path().filename());
    // El ejecutable, lo último: mientras tanto, el que se abra sabe arreglar una sustitución cortada.
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return std::pair(a.extension() == L".exe", a) < std::pair(b.extension() == L".exe", b); });
    return v;
}
void move(const fs::path &from, const fs::path &to) {
    std::error_code ec;
    for (int i = 0; i < 20; ++i) {  // un antivirus puede retener un fichero un instante
        fs::rename(from, to, ec);
        if (!ec) return;
        Sleep(100);
    }
    throw std::runtime_error("no se puede cambiar " + util::to_utf8(from.filename()) + ": " + ec.message());
}
// Devuelve a su sitio lo que haya en `old`. Lo nuevo que ocupara ese nombre va a `aside`.
void put_back(const fs::path &root, const fs::path &old, const fs::path &retired) {
    std::error_code ec;
    fs::path aside;  // siempre una carpeta sin usar: en las de antes puede quedar un ejecutable todavía en marcha
    for (int i = 1; aside.empty() || fs::exists(aside, ec); ++i) aside = retired / std::to_string(i);
    fs::create_directories(aside, ec);
    for (const auto &n : names(old)) {
        if (belongs_to_player(n)) continue;
        if (fs::exists(root / n, ec)) move(root / n, aside / n);
        move(old / n, root / n);
    }
}
}

int compare_versions(std::string_view a, std::string_view b) {
    const auto parts = [](std::string_view s) {
        if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.remove_prefix(1);
        std::array<int, 4> n{0, 0, 0, 0};
        for (int i = 0; i < 3; ++i) {
            const auto r = std::from_chars(s.data(), s.data() + s.size(), n[static_cast<std::size_t>(i)]);
            s.remove_prefix(static_cast<std::size_t>(r.ptr - s.data()));
            if (s.empty() || s[0] != '.') break;
            s.remove_prefix(1);
        }
        n[3] = s.empty();
        return std::pair(n, std::string(s));
    };
    const auto x = parts(a), y = parts(b);
    return x < y ? -1 : y < x ? 1 : 0;
}

namespace {
Release read_release(const Json &j) {
    Release r;
    r.version = j.string("tag_name"), r.notes = j.string("body");
    if (!r.version.empty() && r.version[0] == 'v') r.version.erase(0, 1);
    if (r.version.empty() || r.version.size() > 32 || r.version.find_first_not_of("0123456789.abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-") != std::string::npos || r.version.find("..") != std::string::npos) throw std::runtime_error("la publicacion no dice su version");
    if (const auto *a = j.get("assets")) for (const auto &f : a->list) {
        const auto name = f.string("name");
        if (!name.ends_with(".zip") || !r.file.empty()) continue;
        r.file = name, r.address = f.string("browser_download_url");
        if (const auto d = f.string("digest"); d.starts_with("sha256:") && d.size() == 71) r.sha256 = d.substr(7);
        if (const auto *n = f.get("size")) std::from_chars(n->text.data(), n->text.data() + n->text.size(), r.bytes);
    }
    if (r.address.empty() || r.sha256.empty() || !r.bytes || r.bytes > 4'000'000'000ull) throw std::runtime_error("la publicacion no trae un paquete con su huella");
    if (const auto at = r.notes.find("compatibilidad:"); at != std::string::npos) {
        const auto end = r.notes.find('\n', at);
        const std::string line = r.notes.substr(at, end - at);
        r.module = tag_value(line, "modulo"), r.runtime = tag_value(line, "runtime");
        r.notes.erase(at, end == std::string::npos ? end : end - at + 1);
    }
    return r;
}
}

Release parse_release(std::string_view text) {
    const Json j = Reader(text).read();
    if (j.type != Json::Type::list) return read_release(j);
    std::optional<Release> best;
    for (const auto &one : j.list) {
        if (const auto *d = one.get("draft"); d && d->text == "true") continue;
        try {
            Release r = read_release(one);
            if (!best || compare_versions(r.version, best->version) > 0) best = std::move(r);
        } catch (const std::exception &) {}  // una publicación sin paquete no tapa a las demás
    }
    if (!best) throw std::runtime_error("no hay ninguna publicacion con un paquete y su huella");
    return *best;
}

bool belongs_to_player(const fs::path &name) {
    static constexpr const wchar_t *own[] = {L"partidas", L"config", L"iso", L"cinematicas", L"aventura", L"cache", L"recursos", L"actualizaciones", L"captures"};
    std::wstring n = name.wstring();
    std::transform(n.begin(), n.end(), n.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
    return n.empty() || n[0] == L'.' || std::find(std::begin(own), std::end(own), n) != std::end(own);
}

void apply_update(const fs::path &root, const fs::path &fresh, const fs::path &folder, const std::string &version) {
    const auto old = folder / "anterior", aside = folder / "retirada";
    std::error_code ec;
    fs::remove_all(old, ec), fs::remove_all(aside, ec);
    fs::create_directories(old);
    mark(folder, "sustituyendo", version);
    try {
        for (const auto &n : names(fresh)) {
            if (belongs_to_player(n)) continue;
            if (fs::exists(root / n, ec)) move(root / n, old / n);
            move(fresh / n, root / n);
        }
    } catch (const std::exception &) {
        put_back(root, old, aside);
        mark(folder, "deshecha", version);
        throw;
    }
    mark(folder, "nueva", version);
}

// Los temas que haya puesto el jugador se fueron con la carpeta temas/ de antes: la cambia entera la versión que actualiza. Se copian, no se mueven,
// para que volver atrás la encuentre completa. Los que trae el paquete son los del paquete.
static void keep_themes(const fs::path &root, const fs::path &old) {
    std::error_code ec;
    for (const auto &n : names(old / "temas"))
        if (!fs::exists(root / "temas" / n, ec)) fs::copy(old / "temas" / n, root / "temas" / n, fs::copy_options::recursive, ec);
}

Settled settle_update(const fs::path &root, const fs::path &folder) {
    const auto [phase, version] = mark(folder);
    std::error_code ec;
    if (phase == "nueva") return keep_themes(root, folder / "anterior"), mark(folder, "probando", version), Settled{version, false};
    if (phase == "sustituyendo" || phase == "probando" || phase == "volviendo") {
        const bool pending = !names(folder / "anterior").empty();
        mark(folder, "volviendo", version);
        put_back(root, folder / "anterior", folder / "retirada");
        return mark(folder, "restaurada", version), Settled{{}, pending};
    }
    fs::remove_all(folder / "retirada", ec), fs::remove_all(folder / "nueva", ec);  // el ejecutable que estaba en marcha al cambiarlo, y restos
    return {};
}

void confirm_update(const fs::path &folder) {
    if (const auto [phase, version] = mark(folder); phase == "probando") mark(folder, "bien", version);
}

bool can_restore(const fs::path &folder) {
    const auto phase = mark(folder).first;
    return phase == "bien" && !names(folder / "anterior").empty();
}

void restore_previous(const fs::path &root, const fs::path &folder) {
    const auto version = mark(folder).second;
    std::error_code ec;
    fs::remove_all(folder / "retirada", ec);
    mark(folder, "volviendo", version);
    put_back(root, folder / "anterior", folder / "retirada");
}

Updater::~Updater() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

void Updater::set(Step s, Failure f, const std::string &detail) {
    std::lock_guard g(lock_);
    state_.step = s, state_.failure = f, state_.detail = detail, ++state_.change;
}

void Updater::run(std::function<void()> work) {
    if (thread_.joinable()) cancel_ = true, thread_.join();
    cancel_ = false;
    thread_ = std::thread(std::move(work));
}

void Updater::check(const std::string &source, const std::string &current) {
    set(Step::checking);
    run([=, this] {
        std::string answer;
        try { fetch(source, 4u << 20, [&](const char *p, std::size_t n) { return answer.append(p, n), !cancel_; }); }
        catch (const std::exception &e) { return set(Step::failed, Failure::network, e.what()); }
        try {
            Release r = parse_release(answer);
            if (!web(r.address) && util::from_utf8(r.address).is_relative()) r.address = util::to_utf8(util::from_utf8(source).parent_path() / util::from_utf8(r.address));  // paquete local de prueba
            const bool newer = compare_versions(r.version, current) > 0;
            { std::lock_guard g(lock_); state_.release = r; }
            set(newer ? Step::found : Step::none);
        } catch (const std::exception &e) { set(Step::failed, Failure::answer, e.what()); }
    });
}

void Updater::download(const fs::path &folder) {
    const Release r = state().release;
    { std::lock_guard g(lock_); state_.got = 0; }
    set(Step::downloading);
    run([=, this] {
        std::error_code ec;
        const auto zip = folder / "paquete.parcial", fresh = folder / "nueva";
        fs::create_directories(folder, ec);
        fs::remove_all(fresh, ec);
        if (const auto s = fs::space(folder, ec); !ec && s.available < r.bytes * 4 + 500'000'000) return set(Step::failed, Failure::space);
        try {
            std::ofstream out(zip, std::ios::binary | std::ios::trunc);
            fetch(r.address, r.bytes, [&](const char *p, std::size_t n) {
                out.write(p, static_cast<std::streamsize>(n));
                std::lock_guard g(lock_);
                state_.got += n;
                return !cancel_ && out.good();
            });
            if (!cancel_ && !out.flush()) return set(Step::failed, Failure::space);
        } catch (const std::exception &e) { return fs::remove(zip, ec), set(Step::failed, Failure::network, e.what()); }
        if (cancel_) return fs::remove(zip, ec), set(Step::failed, Failure::cancelled);
        set(Step::checking_package);
        if (fs::file_size(zip, ec) != r.bytes || util::hex(util::sha256(util::read_file(zip, 4'000'000'000ull))) != r.sha256) return fs::remove(zip, ec), set(Step::failed, Failure::hash);
        // Windows trae el descompresor. Tiene que contener el programa entero y arrancar: si no, no se toca nada.
        fs::create_directories(fresh, ec);
        wchar_t system[MAX_PATH];
        GetSystemDirectoryW(system, MAX_PATH);
        std::string said;
        const auto listen = [&](const std::string &l) { said = l; };
        const int code = run_process({fs::path(system) / "tar.exe", {"-xf", util::to_utf8(zip), "-C", util::to_utf8(fresh)}, folder, {}, false}, listen, cancel_);
        fs::remove(zip, ec);
        auto base = fresh;  // el programa puede venir dentro de una única carpeta
        if (const auto in = names(fresh); in.size() == 1 && fs::is_directory(fresh / in[0], ec)) base = fresh / in[0];
        const auto exe = base / "DQ8 Native Recomp.exe";
        if (code || !fs::exists(exe, ec) || !fs::exists(base / "kit/kit.txt", ec) || !fs::is_directory(base / "temas", ec)) return set(Step::failed, cancel_ ? Failure::cancelled : Failure::package, said);
        said.clear();
        if (run_process({exe, {"version"}, base, {}, false}, listen, cancel_) || said != r.version) return set(Step::failed, cancel_ ? Failure::cancelled : Failure::package, said);
        { std::lock_guard g(lock_); package_ = base; }
        set(Step::ready);
    });
}

}
