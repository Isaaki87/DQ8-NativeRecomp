// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "zing/generator.hpp"
#include "util/lock.hpp"
#include "util/sleep.hpp"
#include "zing/clip.hpp"
#include "zing/mpeg2.hpp"
#include "zing/playing.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <d3dkmthk.h>
#endif

namespace alchemy::zing {
namespace fs = std::filesystem;
namespace {
// Al reanudar se rehace desde el corte de plano anterior, donde el modelo empieza de cero: sale lo mismo que sin cortar. En planos más
// largos que esto (casi no hay) la diferencia es de unos 45 dB, por debajo de la del códec.
constexpr std::uint32_t kWarm = 250;
constexpr double kBitsPerPixel = 0.16;      // medido; se corrige con lo ya generado
constexpr std::uint64_t kReserve = 2'000'000'000;  // espacio que siempre se deja libre en el disco
double now_s() { return static_cast<double>(util::now_ns()) / 1e9; }

// Imágenes originales ya en RGB, con los cortes de plano marcados.
class Source {
public:
    explicit Source(std::vector<std::uint8_t> stream) : video_(std::move(stream)) {}
    std::uint32_t count() const { return video_.pictures(); }
    const Rgb &at(std::uint32_t i) { return load(i).rgb; }
    bool same_as_previous(std::uint32_t i) { return i && at(i) == at(i - 1); }
    bool cut(std::uint32_t i) {  // la imagen i no continúa a la anterior
        if (!i || i >= count()) return true;
        const float d = change(i), before = i > 1 ? change(i - 1) : 0, after = i + 1 < count() ? change(i + 1) : 0;
        return d > 9 && d > 2.2f * std::max(before, after);
    }
private:
    struct Item { std::uint32_t number; Rgb rgb; std::array<float, 32 * 28> thumb; };
    float change(std::uint32_t i) {
        const auto a = load(i).thumb, b = load(i - 1).thumb;
        float d = 0;
        for (std::size_t k = 0; k < a.size(); ++k) d += std::abs(a[k] - b[k]);
        return d / static_cast<float>(a.size());
    }
    const Item &load(std::uint32_t i) {
        for (const auto &x : items_) if (x.number == i) return x;
        if (items_.empty() || i < next_ || i > next_ + 40) items_.clear(), video_.seek(i > 12 ? i - 12 : 0), next_ = i > 12 ? i - 12 : 0;
        for (;;) {
            const auto p = video_.next();
            if (!p || p->width != 512 || p->height != 448) throw std::runtime_error("la cinematica no tiene el tamano esperado");
            Item x{next_++, {}, {}};
            to_rgb(*p, true, x.rgb);
            for (std::size_t y = 0; y < 448; ++y)
                for (std::size_t c = 0; c < 512; ++c) x.thumb[y / 16 * 32 + c / 16] += p->y[y * 512 + c] / 256.0f;
            items_.push_back(std::move(x));
            if (items_.size() > 16) items_.pop_front();
            if (items_.back().number == i) return items_.back();
        }
    }
    Mpeg2 video_;
    std::deque<Item> items_;
    std::uint32_t next_ = 0;
};

// Codifica en otro hilo: la GPU no espera al códec.
class Encoder {
public:
    Encoder(const fs::path &path, int w, int h) : width_(w), height_(h), writer_(path, w, h, 75), thread_([this] { run(); }) {}
    ~Encoder() { close(); }
    void add(Rgb picture) {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return queue_.size() < 4 || !error_.empty(); });
        if (!error_.empty()) throw std::runtime_error(error_);
        queue_.push_back(std::move(picture)), changed_.notify_all();
    }
    void finish() {
        close();
        if (!error_.empty()) throw std::runtime_error(error_);
        writer_.finish();
    }
private:
    void close() {
        { std::lock_guard lock(mutex_); ended_ = true; }
        changed_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    void run() {
        std::vector<std::uint8_t> nv12;
        for (;;) {
            Rgb p;
            {
                std::unique_lock lock(mutex_);
                changed_.wait(lock, [&] { return ended_ || !queue_.empty(); });
                if (queue_.empty()) return;
                p = std::move(queue_.front()), queue_.pop_front(), changed_.notify_all();
            }
            try { rgb_to_nv12(p.data(), width_, height_, nv12), writer_.add(nv12.data()); }
            catch (const std::exception &e) { std::lock_guard lock(mutex_); error_ = e.what(), changed_.notify_all(); return; }
        }
    }
    int width_, height_;
    ClipWriter writer_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<Rgb> queue_;
    bool ended_ = false;
    std::string error_;
    std::thread thread_;
};

// El MP4 lleva la fecha de creación: a cero, el mismo trabajo da siempre los mismos bytes.
void clear_dates(std::vector<std::uint8_t> &d, std::size_t from, std::size_t to) {
    for (std::size_t p = from; p + 8 <= to;) {
        const std::size_t size = static_cast<std::size_t>(d[p]) << 24 | static_cast<std::size_t>(d[p + 1]) << 16 | static_cast<std::size_t>(d[p + 2]) << 8 | d[p + 3];
        const std::string kind(d.begin() + static_cast<std::ptrdiff_t>(p) + 4, d.begin() + static_cast<std::ptrdiff_t>(p) + 8);
        if (size < 8 || size > to - p) return;
        if (kind == "moov" || kind == "trak" || kind == "mdia") clear_dates(d, p + 8, p + size);
        else if ((kind == "mvhd" || kind == "tkhd" || kind == "mdhd") && size > 28) std::fill_n(d.begin() + static_cast<std::ptrdiff_t>(p) + 12, d[p + 8] ? 16 : 8, std::uint8_t{0});
        p += size;
    }
}

struct Power { bool battery = false; int percent = 100; };
Power power() {
    Power p;
#ifdef _WIN32
    SYSTEM_POWER_STATUS s{};
    if (GetSystemPowerStatus(&s) && s.ACLineStatus == 0) p.battery = true, p.percent = s.BatteryLifePercent <= 100 ? s.BatteryLifePercent : 100;
#endif
    return p;
}

// Lo que se lleva el proceso, para que nada suyo compita con el juego: nada de esto pide permisos ni sale del propio proceso.
void step_aside(bool playing) {
#ifdef _WIN32
    const HANDLE me = GetCurrentProcess();
    SetPriorityClass(me, playing ? IDLE_PRIORITY_CLASS : BELOW_NORMAL_PRIORITY_CLASS);
    D3DKMTSetProcessSchedulingPriorityClass(me, playing ? D3DKMT_SCHEDULINGPRIORITYCLASS_IDLE : D3DKMT_SCHEDULINGPRIORITYCLASS_BELOW_NORMAL);  // la cola de la GPU
    if (!playing) return;
    // Uno de cada cuatro núcleos lógicos como mucho, los últimos, y a la frecuencia más eficiente.
    DWORD_PTR mine = 0, all = 0;
    if (GetProcessAffinityMask(me, &mine, &all) && mine) {
        int total = 0;
        for (int i = 0; i < 64; ++i) total += (mine >> i & 1) != 0;
        DWORD_PTR some = 0;
        int left = std::max(1, total / 4);
        for (int i = 63; i >= 0 && left; --i) if (mine >> i & 1) some |= DWORD_PTR{1} << i, --left;
        SetProcessAffinityMask(me, some);
    }
    PROCESS_POWER_THROTTLING_STATE eco{PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, PROCESS_POWER_THROTTLING_EXECUTION_SPEED};
    SetProcessInformation(me, ProcessPowerThrottling, &eco, sizeof eco);
#else
    (void)playing;
#endif
}

std::uint64_t free_ram() {
#ifdef _WIN32
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) return m.ullAvailPhys;
#endif
    return ~0ull;
}

// ZING Eco. Reparte descansos cortos entre imágenes: baja la potencia media sin tocar relojes, límites ni nada del sistema.
// Acompañando a una partida, además, sube de carga despacio y la suelta de golpe en cuanto el juego nota algo.
class Governor {
public:
    Governor(Profile profile, const Gpu *gpu, bool accompany) : profile_(profile), gpu_(gpu), accompany_(accompany) { if (accompany) duty_ = 0.05; }
    double duty() const { return duty_; }
    double temperature() const { return state_.temperature; }
    double busy() const { return busy_; }
    void worked(double seconds, const std::atomic<bool> &cancel) {
        busy_ += seconds, debt_ += seconds * (1 / duty_ - 1);
        // Tardar mucho más que en el mejor momento es que la GPU está con otra cosa.
        best_ = best_ > 0 ? std::min(best_ * 1.001, seconds) : seconds;
        if (accompany_ && seconds > best_ * 4 && seconds > 0.03) ++crowded_; else crowded_ = 0;
        look();
        while (debt_ > 0.002 && !cancel) {
            const double rest = std::min(debt_, 0.1);
            util::sleep_until_ns(util::now_ns() + static_cast<std::uint64_t>(rest * 1e9));
            debt_ -= rest, look();
            if (hold_until_ > now_s()) { debt_ = 0; break; }
        }
    }
    // Por qué hay que parar ahora mismo; vacío si se puede seguir.
    const char *hold() {
        if (!accompany_) return "";
        look();
        const auto h = Playing::health();
        if (h && h->movie) return "hay una cinematica en pantalla";
        return hold_until_ > now_s() ? "el juego necesita el equipo" : "";
    }
private:
    void look() {
        const double t = now_s();
        if (accompany_ && t - heard_ > 0.1) heard_ = t, listen(t);
        if (t - looked_ > 1) looked_ = t, adjust();
    }
    void listen(double t) {
        const auto h = Playing::health();
        if (!h) return;
        const bool tight = h->slack_ms < 3 || h->sound < 0.4f;
        const bool trouble = known_ && h->troubles != troubles_;
        known_ = true, troubles_ = h->troubles;
        if (!trouble && !tight) {
            // La GPU va más lenta: puede ser el juego o que, casi parada, ha bajado sus relojes. Si el juego va bien, basta con aflojar un poco.
            if (crowded_ >= 3) ceiling_ = std::max(0.1, duty_ * 0.8), duty_ = std::min(duty_, ceiling_), crowded_ = 0;
            return;
        }
        // Cada tropiezo seguido hace esperar el doble; el perdón llega con el tiempo.
        if (t < hold_until_) return;
        penalty_ = std::min(60.0, t - hold_until_ > 60 ? 3.0 : penalty_ * 2);
        hold_until_ = t + penalty_, ceiling_ = std::max(0.05, duty_ * 0.6), duty_ = 0.05, crowded_ = 0;
    }
    void adjust() {
        const Profile p = profile_ != Profile::automatic ? profile_ : accompany_ || power().battery ? Profile::eco : Profile::balanced;
        double top = p == Profile::turbo ? 1.0 : p == Profile::eco ? 0.35 : 0.65;
        const double warm = p == Profile::turbo ? 90 : p == Profile::eco ? 62 : 74;
        if (accompany_) ceiling_ = std::min(1.0, ceiling_ + 0.005), top = std::min(top * 0.6, ceiling_);
        if (gpu_) state_ = gpu_state(*gpu_);
        // Por encima de la temperatura del perfil descansa más; al enfriarse vuelve poco a poco. Jugando, la temperatura la pone el juego.
        if (state_.temperature > (accompany_ ? std::max(warm, 80.0) : warm)) duty_ = std::max(accompany_ ? 0.02 : 0.1, duty_ * 0.93);
        else if (accompany_ || state_.temperature < warm - 3) duty_ += (top - duty_) * (accompany_ ? 0.05 : 0.2);
        duty_ = std::min(duty_, top);
    }
    Profile profile_;
    const Gpu *gpu_;
    const bool accompany_;
    GpuState state_;
    double duty_ = 0.5, debt_ = 0, busy_ = 0, looked_ = 0, heard_ = 0, best_ = 0;
    double ceiling_ = 1, hold_until_ = 0, penalty_ = 1.5;
    std::uint32_t troubles_ = 0;
    int crowded_ = 0;
    bool known_ = false;
};

// Restauradas en orden; recuerda la última para no repetir trabajo entre bloques ni con imágenes iguales.
class Restorer {
public:
    Restorer(Engine &engine, Source &source, Governor &governor, const std::atomic<bool> &cancel, Outcome &out, std::uint32_t warm) : engine_(engine), source_(source), governor_(governor), cancel_(cancel), out_(out), warm_(warm) {}
    const Rgb *get(std::uint32_t i) {  // nada si se cancela
        if (have_ && i == number_) return &now_;
        if (have_ && i + 1 == number_) return &before_;
        if (!have_ || i != number_ + 1) {
            std::uint32_t from = i;
            while (from && i - from < warm_ && !source_.cut(from)) --from;
            engine_.reset(), have_ = false, number_ = from;
            for (std::uint32_t k = from; k < i; ++k) if (!step(k)) return nullptr;
        }
        return step(i) ? &now_ : nullptr;
    }
private:
    bool step(std::uint32_t i) {
        if (cancel_) return false;
        std::swap(before_, now_);
        if (have_ && source_.same_as_previous(i)) now_ = before_, ++out_.reused;
        else {
            const bool first = source_.cut(i);
            if (first) engine_.reset();
            const Rgb now = source_.at(i), before = first ? now : source_.at(i - 1), after = source_.cut(i + 1) ? now : source_.at(i + 1);
            const double t = now_s();
            engine_.restore(before, now, after, now_);
            governor_.worked(now_s() - t, cancel_);
        }
        have_ = true, number_ = i;
        return true;
    }
    Engine &engine_;
    Source &source_;
    Governor &governor_;
    const std::atomic<bool> &cancel_;
    Outcome &out_;
    const std::uint32_t warm_;
    Rgb now_, before_;
    std::uint32_t number_ = 0;
    bool have_ = false;
};

std::uint32_t block_size(int fps) { return fps == 60 ? kBlock * 12 / 5 : kBlock; }

// Lo que hay que saber de cada .MVI sin volver a leerlo entero: se apunta en la carpeta y vale mientras el disco sea el mismo fichero.
class Catalog {
public:
    struct Entry { std::string source; std::uint32_t pictures = 0; int rate = 0; };
    Catalog(fs::path iso, fs::path file, const Movies &movies) : iso_(std::move(iso)), file_(std::move(file)), movies_(movies) {
        std::error_code ec;
        std::ostringstream o;
        o << "zing " << kVersion << " disco " << fs::file_size(iso_, ec) << " " << fs::last_write_time(iso_, ec).time_since_epoch().count();
        head_ = o.str();
        try {
            const auto d = util::read_file(file_, 1u << 16);
            std::istringstream in(std::string(d.begin(), d.end()));
            std::string line, name;
            if (std::getline(in, line) && line == head_) for (Entry e; in >> name >> e.source >> e.pictures >> e.rate;) if (e.source.size() == 64 && e.pictures) known_[name] = e;
        } catch (const std::exception &) {}
    }
    const Entry &get(const Movie &m) {
        if (const auto it = known_.find(m.name); it != known_.end()) return it->second;
        const Mpeg2 v(movies_.video(m));
        known_[m.name] = {source_hash(iso_, m), v.pictures(), v.rate_code()};
        std::ostringstream o;
        o << head_ << "\n";
        for (const auto &[name, e] : known_) o << name << " " << e.source << " " << e.pictures << " " << e.rate << "\n";
        const std::string text = o.str();
        std::error_code ec;
        if (fs::is_directory(file_.parent_path(), ec)) util::write_atomic(file_, std::span(reinterpret_cast<const std::uint8_t *>(text.data()), text.size()), util::Overwrite::yes);
        return known_[m.name];
    }
private:
    fs::path iso_, file_;
    const Movies &movies_;
    std::string head_;
    std::map<std::string, Entry> known_;
};
fs::path catalog_file(const fs::path &store) { return store / "catalogo.txt"; }
}

namespace {
// La cola de prioridades: el orden de la aventura y lo antes que se puede llegar a cada una desde que se empieza, en segundos de juego.
// Las cuatro primeras, medidas con el juego pulsando X sin parar; el resto, estimaciones a la baja. De dónde sale todo: docs/ZING_CATALOGO.md.
struct Moment { const char *prefix; double earliest; };
constexpr Moment kStory[] = {{"L5_CI", 0}, {"TAKA", 0}, {"TOPO", 40}, {"P01", 640}, {"A06_2", 2 * 3600}, {"602_2", 2 * 3600}, {"605", 2.5 * 3600}, {"E904/", 3 * 3600}, {"1905", 4 * 3600}, {"STAFF", 9 * 3600}, {"END", 9 * 3600}, {"EV/URA", 11 * 3600}};
constexpr std::size_t kBoot = 2;  // salen en cada arranque: no dicen por dónde va la partida
}

namespace {
// La misma cinemática en los dos formatos.
std::string either(const std::string &name) { return name.ends_with("_W") ? name.substr(0, name.size() - 2) : name; }
}

std::vector<Movie> choose(const Movies &movies, const Order &o, const std::string &seen) {
    std::vector<std::pair<std::size_t, Movie>> out;
    for (const auto &m : movies.list()) {
        const bool wide = m.name.ends_with("_W");
        if (!o.only.empty()) {
            if (std::find(o.only.begin(), o.only.end(), m.name) == o.only.end()) continue;
        } else if (o.aspect != "todas") {
            if (wide != (o.aspect == "16:9")) continue;
        }
        std::size_t rank = 0;
        while (rank < std::size(kStory) && m.name.rfind(kStory[rank].prefix, 0) != 0) ++rank;
        out.emplace_back(rank, m);
    }
    std::stable_sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.first != b.first ? a.first < b.first : a.second.name < b.second.name; });
    std::vector<Movie> list;
    for (auto &x : out) list.push_back(std::move(x.second));
    if (o.leading && list.size() > o.leading) list.resize(o.leading);
    const auto last = std::find_if(list.begin(), list.end(), [&](const Movie &m) { return either(m.name) == either(seen); });
    if (last != list.end()) std::rotate(list.begin(), last + 1, list.end());
    return list;
}

namespace {
// Lo ya hecho dice cuánto ocupa de verdad cada imagen a ese tamaño.
double bytes_per_picture(const Store &store, int height, int fps) {
    std::uint64_t bytes = 0, pictures = 0;
    for (const auto &i : store.all()) if (i.height == height && i.fps == fps) bytes += i.bytes(), pictures += i.done();
    return pictures > 200 ? static_cast<double>(bytes) / static_cast<double>(pictures) : height * 16.0 / 9 * height * kBitsPerPixel / 8 * (fps == 60 ? 0.6 : 1);
}
std::uint32_t wanted(std::uint32_t pictures, const Order &o) { const auto n = pictures_at(pictures, o.fps); return o.most ? std::min(n, o.most) : n; }
}

Start start_block(const Movies &movies, const Store &store, const Order &order, double rate) {
    Start s;
    Catalog catalog(order.iso, catalog_file(order.store), movies);
    Order whole = order;
    whole.leading = 0;
    double ahead = 0;  // lo que queda hasta cada una en la cola, ella incluida
    std::vector<std::pair<double, double>> line;  // lo de delante, y lo que daría tiempo a hacer jugando antes de que salga
    for (const auto &m : choose(movies, whole)) {
        const auto have = store.load(m.name, order.height, order.fps);
        const std::uint32_t pictures = catalog.get(m).pictures, done = have && have->pictures ? static_cast<std::uint32_t>(static_cast<std::uint64_t>(pictures) * have->done() / have->pictures) : 0;
        ahead += pictures - done;
        double when = 0;
        for (const auto &k : kStory) if (m.name.rfind(k.prefix, 0) == 0) when = k.earliest;
        line.emplace_back(ahead, rate * when);
        s.least = std::max(s.least, static_cast<std::uint32_t>(std::max(0.0, ahead - rate * when)));
    }
    // La cola más corta con la que todas las que quedan llegan a tiempo.
    for (std::size_t n = 0; n <= line.size(); ++n) {
        const double ready = n ? line[n - 1].first : 0;
        if (!std::all_of(line.begin() + static_cast<std::ptrdiff_t>(n), line.end(), [&](const auto &x) { return x.first - ready <= x.second; })) continue;
        s.movies = static_cast<std::uint32_t>(n), s.missing = static_cast<std::uint32_t>(ready);
        break;
    }
    return s;
}

Estimate estimate(const Movies &movies, const Store &store, const Order &order) {
    Estimate e;
    Catalog catalog(order.iso, catalog_file(order.store), movies);
    for (const auto &m : choose(movies, order)) {
        const auto &v = catalog.get(m);
        Order o = order;
        if (v.rate != 3) o.fps = 25;  // solo se conocen a 25; con otra cadencia no se interpola
        const std::uint32_t n = wanted(v.pictures, o);
        const auto have = store.load(m.name, o.height, o.fps);
        e.pictures += n, e.missing += n - std::min(n, have ? have->done() : 0);
    }
    e.bytes = static_cast<std::uint64_t>(static_cast<double>(e.missing) * bytes_per_picture(store, order.height, order.fps));
    return e;
}

namespace {
std::string note(const fs::path &file) {
    try { const auto d = util::read_file(file, 64); return {d.begin(), d.end()}; } catch (const std::exception &) { return {}; }
}
void note(const fs::path &file, const std::string &text) { util::write_atomic(file, std::span(reinterpret_cast<const std::uint8_t *>(text.data()), text.size()), util::Overwrite::yes); }
}

Outcome generate(const Order &asked_order, const std::atomic<bool> &asked, const std::function<void(const Status &)> &report) {
    Order order = asked_order;
    // El formato que se jugó la última vez, hasta que el juego diga otra cosa.
    const fs::path format_file = order.store / "formato.txt";
    if (order.aspect == "juego") order.aspect = note(format_file) == "16:9" ? "16:9" : "4:3";
    Outcome out;
    const double started = now_s();
    fs::create_directories(order.store);
    const util::ProfileLock lock(order.store);
    Store store(order.store);
    store.clean_partial();
    fs::create_directories(order.store / "parcial");
    const Movies movies(order.iso);
    if (choose(movies, order).empty()) throw std::runtime_error("ninguna cinematica con ese nombre");
    const std::vector<Gpu> all = order.cpu ? std::vector<Gpu>{} : gpus();
    const Gpu *gpu = nullptr;
    for (const auto &g : all) if (!gpu && g.index >= 0 && (order.adapter.empty() || g.name.find(order.adapter) != std::string::npos)) gpu = &g;
    if (!order.cpu && !gpu) throw std::runtime_error("no hay una GPU con DirectX 12" + (order.adapter.empty() ? std::string("; prueba --motor cpu") : " que se llame " + order.adapter));
    out.device = gpu ? gpu->name : "CPU";
    step_aside(order.accompany);
#ifdef _WIN32
    if (!order.accompany) SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);  // que el equipo no se duerma a medias; la pantalla sí puede apagarse
#endif
    const int threads = order.threads ? order.threads : std::max(1, static_cast<int>(std::thread::hardware_concurrency()) / 2);
    Catalog catalog(order.iso, catalog_file(order.store), movies);
    const Estimate ahead = order.accompany ? Estimate{} : estimate(movies, store, order);  // contarlas todas la primera vez lleva unos segundos
    std::unique_ptr<Engine> engine;
    Governor governor(order.profile, gpu, order.accompany);
    Status status;
    status.total = ahead.pictures, out.present = status.done = ahead.pictures - ahead.missing, status.bytes_total = ahead.bytes;
    std::uint64_t used = store.bytes();
    double active = 0, last_report = 0;
    std::atomic<bool> cancel{false};  // lo pide el usuario, o se ha cerrado el juego al que acompaña
    const auto stop_now = [&] { return cancel = cancel || asked || (order.accompany && !Playing::now()); };
    const auto tell = [&](const char *state, bool force = false) {
        const double t = now_s();
        if (!force && t - last_report < 1) return;
        last_report = t, status.state = state, status.duty = governor.duty(), status.temperature = governor.temperature();
        status.fps = active > 0 ? static_cast<double>(out.made) / active : 0;
        status.seconds_left = status.fps > 0 ? static_cast<double>(status.total - std::min(status.total, status.done)) / status.fps : 0;
        if (out.made > 200 && status.bytes) status.bytes_total = static_cast<std::uint64_t>(static_cast<double>(status.bytes) / static_cast<double>(out.made) * static_cast<double>(ahead.missing));
        if (report) report(status);
    };
    // Lo último que se ha visto, también de otras partidas: lo que viene después se prepara antes.
    const fs::path seen_file = order.store / "vista.txt";
    std::string seen = note(seen_file);
    std::uint32_t format_since = 0;
    const auto follow = [&] {
        if (!order.accompany) return;
        const auto h = Playing::health();
        if (!h) return;
        // Hasta elegir o cargar partida el juego está en 4:3. Pasar a 16:9 vale en el acto; volver a 4:3, tras un minuto así o al ver una de la aventura.
        const std::string aspect = h->wide ? "16:9" : "4:3", last = h->last;
        const bool boot = last.empty() || std::any_of(kStory, kStory + kBoot, [&](const Moment &m) { return last.rfind(m.prefix, 0) == 0; });
        if (aspect == order.aspect) format_since = h->fields;
        else if (order.aspect != "todas" && order.only.empty() && (h->wide || !boot || h->fields - format_since > 3000)) order.aspect = aspect, format_since = h->fields, note(format_file, aspect);
        if (last.empty() || seen == last) return;
        for (std::size_t i = 0; i < kBoot; ++i) if (std::string(h->last).rfind(kStory[i].prefix, 0) == 0) return;
        seen = h->last;
        note(seen_file, seen);
    };
    // Espera a que se pueda trabajar. Si la espera va para largo, suelta la memoria de la GPU; devuelve si hubo que soltarla.
    double memory_seen = 0;
    const char *short_of = "";
    const auto wait_turn = [&]() -> bool {
        bool waited = false, released = false;
        const double since = now_s();
        while (!stop_now()) {
            const char *why = "";
            const Power p = power();
            if (!order.accompany && !order.even_playing && Playing::now()) why = "esperando al juego";
            else if (p.battery && (p.percent < 20 || (order.accompany && !order.on_battery))) why = "esperando a cargar la bateria";
            else if (*governor.hold()) why = governor.hold();
            else {
                if (now_s() - memory_seen > 1) {
                    memory_seen = now_s();
                    const std::uint64_t need = engine ? 300'000'000 : order.height == 2160 ? 2'500'000'000 : 1'700'000'000;
                    short_of = free_ram() < 1'500'000'000 || (gpu && free_memory(*gpu) < need) ? "falta memoria" : "";
                }
                why = short_of;
            }
            if (!why || !*why) break;
            if (!waited) waited = true, ++out.pauses;
            if (engine && (why == short_of || now_s() - since > 8)) engine.reset(), released = true;
            tell(why), follow();
            std::this_thread::sleep_for(std::chrono::milliseconds(order.accompany ? 100 : 300));
        }
        return released;
    };

    std::vector<std::string> finished;  // de este encargo
    for (bool more = true; more && !stop_now() && out.stopped.empty();) {
        more = false;
        follow();
        for (const auto &m : choose(movies, order, seen)) {
            if (std::find(finished.begin(), finished.end(), m.name) != finished.end()) continue;
            more = true, status.movie = m.name;
            const auto known = catalog.get(m);
            const std::string origin = known.source, planned = seen + order.aspect;
            const int fps = known.rate == 3 ? order.fps : 25;
            Index index = store.load(m.name, order.height, fps).value_or(Index{});
            const std::uint32_t whole = pictures_at(known.pictures, fps), last = order.most ? std::min(whole, order.most) : whole;
            if (index.source == origin && index.pictures == whole && index.done() >= last) { finished.push_back(m.name); break; }  // ya está, lo hiciera quien lo hiciera
            Source source(movies.video(m));
            std::unique_ptr<Restorer> restored;
            const auto ready = [&] {  // con el motor cargado y el tamaño puesto
                if (!engine) engine = std::make_unique<Engine>(order.tools, gpu, threads, order.fps == 60), restored.reset(), out.model = engine->model();
                engine->output(width_for(m.name, order.height), order.height);
                if (!restored) restored = std::make_unique<Restorer>(*engine, source, governor, cancel, out, gpu ? kWarm : kWarm / 10);
            };
            if (wait_turn(); cancel) break;
            ready();
            // Sin los modelos de interpolar en el nombre si no intervienen: así vale lo hecho en otro encargo.
            const std::string model = fps == 60 ? out.model : out.model.substr(0, out.model.find('+'));
            if (index.source != origin || index.model != model || index.pictures != whole) index = Index{m.name, origin, model, kVersion, whole, width_for(m.name, order.height), order.height, fps, {}};
            bool changed = false;  // el jugador ha llegado a otra cinemática: hay algo más urgente
            for (std::uint32_t first = 0; first < last && !stop_now() && !changed;) {
                if (const Block *b = index.at(first)) { first = b->first + b->count; continue; }
                // Bloques de tamaño fijo, salvo los que quedaron a medias al cerrar.
                std::uint32_t end = std::min(whole, (first / block_size(fps) + 1) * block_size(fps));
                for (const auto &b : index.blocks) if (b.first > first) end = std::min(end, b.first);
                const auto guess = static_cast<std::uint64_t>(bytes_per_picture(store, order.height, fps) * (end - first));
                std::error_code ec;
                if (used + guess > order.limit) { out.stopped = "limite de espacio de la carpeta"; break; }
                if (const auto s = fs::space(order.store, ec); !ec && s.available < kReserve + guess) { out.stopped = "queda poco espacio en el disco"; break; }
                const fs::path temporary = order.store / "parcial" / "bloque.mp4";
                std::uint32_t k = first;
                {
                    Encoder encoder(temporary, index.width, index.height);
                    for (; k < end; ++k) {
                        if (wait_turn()) restored.reset();
                        if (cancel) break;
                        ready();
                        const double t = now_s();
                        // La imagen k a 60 por segundo cae en la original 5k/12: exacto en enteros, sin deriva.
                        const std::uint32_t base = fps == 60 ? k * 5 / 12 : k, part = fps == 60 ? k * 5 % 12 : 0;
                        Rgb made;
                        if (!part || base + 1 >= source.count() || source.cut(base + 1)) {  // en un corte se queda la anterior hasta el instante del corte
                            const Rgb *r = restored->get(base);
                            if (!r) break;
                            made = *r;
                        } else {
                            const Rgb *b = restored->get(base + 1);
                            if (!b) break;
                            const Rgb *a = restored->get(base);
                            if (source.same_as_previous(base + 1)) made = *a, ++out.reused;
                            else {
                                const double s = now_s();
                                engine->between(*a, *b, static_cast<float>(part) / 12.0f, made);
                                governor.worked(now_s() - s, cancel);
                            }
                        }
                        encoder.add(std::move(made));
                        ++out.made, ++status.done, active += now_s() - t;
                        tell("generando"), stop_now();
                    }
                    if (k < end && k - first < 5) { out.made -= k - first; break; }  // casi nada: no merece un bloque
                    encoder.finish();
                }
                auto data = util::read_file(temporary, 1u << 28);
                clear_dates(data, 0, data.size());
                store.add(index, first, k - first, data);
                fs::remove(temporary, ec);
                ++out.blocks, used += data.size(), status.bytes += data.size(), first = k;
                follow(), changed = seen + order.aspect != planned;
            }
            if (!cancel && !changed && out.stopped.empty()) finished.push_back(m.name);
            break;
        }
    }
    tell(cancel ? "cancelado" : "terminado", true);
    store.clean_partial();
#ifdef _WIN32
    SetThreadExecutionState(ES_CONTINUOUS);
#endif
    out.cancelled = cancel, out.seconds = now_s() - started, out.busy_seconds = governor.busy();
    return out;
}

}
