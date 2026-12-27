// The panel's remote control, on RTXUI (https://github.com/ArthurSonzogni/RTXUI): connects to the
// socket uc_log_printer opens for the firmware's "control" duplex channel and speaks Protocol.hpp
// over it. By default that is build/rtt_log/<target>/duplex.0.sock of whichever `just log` runs.
//
//   psu_hmi_tui                                  the running printer's socket
//   psu_hmi_tui <path/to/duplex.0.sock>
//   psu_hmi_tui --dump [CH1=255,0,0] [ch9=255] [panel] ...   no screen: sets, then prints States
//
// Every LED can be set to a colour, each PCA9956B output on its own, so that the LEDs (and
// which output drives which) can be told apart on the board. The panel is the truth: the screen
// shows the State it reports. Escape or Ctrl+C quits.

#include "Panel.hpp"
#include "Protocol.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <rtxui/rtxui.hpp>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace std::chrono_literals;

/// Where this tree's printers put their sockets (tui/CMakeLists.txt).
constexpr char const* rttLogDir = TUI_RTT_LOG_DIR;

/// The link to the panel: reconnects on its own, hands every State to `onState` (on its own
/// thread) and says when it connects or drops.
class Link {
public:
    Link(std::string                                 path,
         std::function<void(Protocol::State const&)> onState,
         std::function<void(bool)>                   onLink)
      : path_{std::move(path)}
      , onState_{std::move(onState)}
      , onLink_{std::move(onLink)}
      , thread_{[this] { run(); }} {}

    Link(Link const&)            = delete;
    Link& operator=(Link const&) = delete;

    ~Link() {
        stop_ = true;
        closeSocket();
        thread_.join();
    }

    [[nodiscard]] bool connected() const { return connected_; }

    void send(Protocol::Command const& command) {
        std::vector<std::byte> frame;
        if(!Protocol::Packager::pack(frame, command)) { return; }
        std::lock_guard const lock{mutex_};
        if(fd_ >= 0) { static_cast<void>(::send(fd_, frame.data(), frame.size(), MSG_NOSIGNAL)); }
    }

private:
    void closeSocket() {
        std::lock_guard const lock{mutex_};
        if(fd_ >= 0) {
            ::shutdown(fd_, SHUT_RDWR);
            ::close(fd_);
            fd_ = -1;
        }
    }

    [[nodiscard]] static int openUnix(std::string const& path) {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if(path.size() >= sizeof(address.sun_path)) { return -1; }
        std::copy(path.begin(), path.end(), address.sun_path);
        int const fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if(fd < 0) { return -1; }
        if(::connect(fd, reinterpret_cast<sockaddr const*>(&address), sizeof(address)) == 0) {
            return fd;
        }
        ::close(fd);
        return -1;
    }

    /// `path_` empty: whichever printer of this build tree serves the channel.
    [[nodiscard]] int open() const {
        if(!path_.empty()) { return openUnix(path_); }
        std::error_code ec;
        for(auto const& target : std::filesystem::directory_iterator{rttLogDir, ec}) {
            auto const fd = openUnix((target.path() / "duplex.0.sock").string());
            if(fd >= 0) { return fd; }
        }
        return -1;
    }

    void run() {
        while(!stop_) {
            auto const fd = open();
            if(fd < 0) {
                std::this_thread::sleep_for(500ms);
                continue;
            }
            {
                std::lock_guard const lock{mutex_};
                fd_ = fd;
            }
            connected_ = true;
            onLink_(true);
            send(Protocol::Command{Protocol::Get{}});

            std::vector<std::byte>     buffer;
            std::array<std::byte, 256> chunk{};
            while(!stop_) {
                auto const n = ::recv(fd, chunk.data(), chunk.size(), 0);
                if(n <= 0) { break; }
                buffer.insert(buffer.end(), chunk.begin(), chunk.begin() + n);
                while(!buffer.empty()) {
                    Protocol::Report report{};
                    auto const       result = Protocol::Packager::unpack(buffer, report);
                    auto const       used   = result ? result->consumed : result.error().consumed;
                    buffer.erase(buffer.begin(),
                                 buffer.begin() + static_cast<std::ptrdiff_t>(used));
                    if(result) {
                        if(auto const* s = std::get_if<Protocol::State>(&report)) { onState_(*s); }
                    } else if(used == 0) {
                        break;
                    }
                }
            }
            connected_ = false;
            closeSocket();
            onLink_(false);
            std::this_thread::sleep_for(500ms);
        }
    }

    std::string                                 path_;
    std::function<void(Protocol::State const&)> onState_;
    std::function<void(bool)>                   onLink_;
    std::mutex                                  mutex_;
    int                                         fd_{-1};
    std::atomic<bool>                           connected_{false};
    std::atomic<bool>                           stop_{false};
    std::thread                                 thread_;
};

struct Colour {
    std::uint8_t     r{};
    std::uint8_t     g{};
    std::uint8_t     b{};
    std::string_view name;
};

/// "Identify": every LED its own colour, so each one on the board can be named at a glance.
constexpr std::array<Colour, Protocol::leds> identifyColours{
  {
   {255, 0, 0, "red"},
   {0, 255, 0, "green"},
   {0, 0, 255, "blue"},
   {255, 160, 0, "yellow"},
   {0, 255, 255, "cyan"},
   {255, 0, 255, "magenta"},
   {255, 255, 255, "white"},
   {255, 40, 0, "orange"},
   }
};

[[nodiscard]] std::string css(std::uint8_t r,
                              std::uint8_t g,
                              std::uint8_t b) {
    return "rgb(" + std::to_string(r) + ", " + std::to_string(g) + ", " + std::to_string(b) + ")";
}

[[nodiscard]] std::optional<std::size_t> toIndex(std::string const& text,
                                                 std::size_t        limit) {
    std::size_t value{};
    auto const [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if(ec != std::errc{} || end != text.data() + text.size() || value >= limit) {
        return std::nullopt;
    }
    return value;
}

/// One RGB LED as the panel reports it.
struct LedRow {
    std::string index;
    std::string name;
    std::string swatch;     ///< CSS colour of what the outputs are set to
    std::string values;     ///< "r g b" PWM values
    std::string channels;   ///< "LED9 10 11"
    std::string flags;      ///< the PCA9956B's error flags of its three outputs
    std::string input;      ///< knob count / pressed
    std::string rowClass;

    bool operator==(LedRow const&) const = default;
};

void Fields(LedRow const&     r,
            rtxui::FieldSink& out) {
    out("index", r.index);
    out("name", r.name);
    out("swatch", r.swatch);
    out("values", r.values);
    out("channels", r.channels);
    out("flags", r.flags);
    out("input", r.input);
    out("rowClass", r.rowClass);
}

/// One PCA9956B output.
struct ChannelCell {
    std::string index;
    std::string label;   ///< "LED9 VOLTAGE r"
    std::string value;
    std::string cellClass;

    bool operator==(ChannelCell const&) const = default;
};

void Fields(ChannelCell const& c,
            rtxui::FieldSink&  out) {
    out("index", c.index);
    out("label", c.label);
    out("value", c.value);
    out("cellClass", c.cellClass);
}

/// Which LED and colour drives output `channel`: "VOLTAGE r".
[[nodiscard]] std::string outputName(std::size_t channel) {
    for(auto const& led : Panel::map) {
        if(led.r == channel) { return std::string{led.name} + " r"; }
        if(led.g == channel) { return std::string{led.name} + " g"; }
        if(led.b == channel) { return std::string{led.name} + " b"; }
    }
    return "?";
}

class PanelApp : public rtxui::Component<PanelApp> {
public:
    std::string              linkText  = "looking for the printer's duplex.0.sock ...";
    std::string              linkClass = "bad";
    std::string              modeText  = "-";
    std::string              u3Text    = "-";
    std::vector<LedRow>      leds;
    std::vector<ChannelCell> outputs;
    std::string              selectedName;
    int                      red   = 0;
    int                      green = 0;
    int                      blue  = 0;

    std::string_view view = R"html(
      <div class="app">
        <div class="bar">
          <span class="title">psu_hmi</span>
          <span class="{linkClass}">{linkText}</span>
          <span>LEDs: <strong>{modeText}</strong></span>
          <span>U3: {u3Text}</span>
        </div>

        <div class="actions">
          <button onclick="identify">Identify (each LED its own colour)</button>
          <button onclick="allWhite">All white</button>
          <button onclick="allOff">All off</button>
          <button onclick="panelTest">Back to the panel test</button>
        </div>

        <div class="head">
          <span class="c-name">LED</span>
          <span class="c-swatch">shown</span>
          <span class="c-values">r g b</span>
          <span class="c-channels">outputs</span>
          <span class="c-flags">U3 flags r/g/b</span>
          <span class="c-input">input</span>
        </div>
        <for each="{leds}" as="led">
          <div class="row {led.rowClass}">
            <button class="c-name name" onclick="select({led.index})">{led.name}</button>
            <span class="c-swatch swatch" style="background-color: {led.swatch};"></span>
            <span class="c-values">{led.values}</span>
            <span class="c-channels">{led.channels}</span>
            <span class="c-flags">{led.flags}</span>
            <span class="c-input">{led.input}</span>
            <button class="pick r" onclick="paintRed({led.index})">R</button>
            <button class="pick g" onclick="paintGreen({led.index})">G</button>
            <button class="pick b" onclick="paintBlue({led.index})">B</button>
            <button class="pick w" onclick="paintWhite({led.index})">W</button>
            <button class="pick off" onclick="paintOff({led.index})">off</button>
          </div>
        </for>

        <div class="editor">
          <span class="title">{selectedName}</span>
          <div class="slider-row"><span class="r">red  </span><slider value="{red}" min="0" max="255" step="5" width="40" onchange="mixed" /><span>{red}</span></div>
          <div class="slider-row"><span class="g">green</span><slider value="{green}" min="0" max="255" step="5" width="40" onchange="mixed" /><span>{green}</span></div>
          <div class="slider-row"><span class="b">blue </span><slider value="{blue}" min="0" max="255" step="5" width="40" onchange="mixed" /><span>{blue}</span></div>
        </div>

        <div class="head">PCA9956B outputs - click one to switch it between 0 and 255 on its own</div>
        <div class="grid">
          <for each="{outputs}" as="out">
            <button class="cell {out.cellClass}" onclick="toggle({out.index})">{out.label} {out.value}</button>
          </for>
        </div>
        <div class="hint">Tab / arrows / mouse; Escape or Ctrl+C quits. "shorted" is what a lit LED reads here: its cathode sits near 12 V.</div>
      </div>

      <style>
        self {
          display: block;
          background-color: rgb(13, 17, 23);
          color: rgb(230, 237, 243);
          width: 100%;
          height: 100%;
          /* RTXUI 0.1.4 collapses runs of spaces under normal: the slider labels pad with them ("red  "). pre-wrap
             keeps them, as 0.1.1's normal did. */
          white-space: pre-wrap;
        }
        .app { padding: 0 1; }
        .bar { display: flex; gap: 3; margin-bottom: 1; }
        .title { color: rgb(88, 166, 255); font-weight: bold; }
        .good { color: rgb(63, 185, 80); }
        .bad { color: rgb(248, 81, 73); }
        .actions { display: flex; gap: 1; margin-bottom: 1; }
        button {
          background-color: rgb(33, 38, 45);
          color: rgb(230, 237, 243);
          padding: 0 1;
        }
        button:hover, button:focus {
          background-color: rgb(56, 139, 253);
          color: white;
        }
        .head { display: flex; color: rgb(139, 148, 158); margin-top: 1; }
        .row { display: flex; }
        .row.selected { background-color: rgb(30, 46, 84); }
        .c-name { width: 12; }
        .c-swatch { width: 8; margin-right: 1; }
        .c-values { width: 13; }
        .c-channels { width: 14; }
        .c-flags { width: 26; }
        .c-input { width: 16; }
        .name { text-align: left; }
        .swatch { height: 1; }
        .pick { margin-left: 1; }
        .r { color: rgb(255, 90, 90); }
        .g { color: rgb(90, 220, 90); }
        .b { color: rgb(110, 150, 255); }
        .editor { border: round; border-color: rgb(48, 54, 61); padding: 0 1; margin-top: 1; width: 60; }
        .slider-row { display: flex; gap: 2; }
        .grid { display: grid; grid-template-columns: 1fr 1fr 1fr 1fr; gap: 0 1; }
        .cell { text-align: left; }
        .cell.on { background-color: rgb(46, 90, 50); }
        .hint { color: rgb(110, 118, 129); margin-top: 1; }
      </style>
    )html";

    PanelApp() {
        Bind(linkText);
        Bind(linkClass);
        Bind(modeText);
        Bind(u3Text);
        Bind(leds);
        Bind(outputs);
        Bind(selectedName);
        Bind(red);
        Bind(green);
        Bind(blue);
        Bind(identify);
        Bind(allWhite);
        Bind(allOff);
        Bind(panelTest);
        Bind(select);
        Bind(paintRed);
        Bind(paintGreen);
        Bind(paintBlue);
        Bind(paintWhite);
        Bind(paintOff);
        Bind(mixed);
        Bind(toggle);
        rebuild();
    }

    /// Starts the link; its reports come back on the UI thread through PostTask.
    void connect(std::string path) {
        link_ = std::make_unique<Link>(
          std::move(path),
          [this](Protocol::State const& s) { rtxui::PostTask([this, s] { take(s); }); },
          [this](bool up) { rtxui::PostTask([this, up] { linked(up); }); });
    }

    void identify() {
        for(std::size_t i = 0; i < identifyColours.size(); ++i) {
            auto const& c = identifyColours[i];
            setLed(i, c.r, c.g, c.b);
        }
    }

    void allWhite() {
        for(std::size_t i = 0; i < Protocol::leds; ++i) { setLed(i, 255, 255, 255); }
    }

    void allOff() {
        for(std::size_t i = 0; i < Protocol::leds; ++i) { setLed(i, 0, 0, 0); }
    }

    void panelTest() { send(Protocol::Mode{.remote = false}); }

    void select(std::string index) {
        if(auto const i = toIndex(index, Protocol::leds)) {
            selected_ = *i;
            loadSliders();
            rebuild();
        }
    }

    void paintRed(std::string index) { paint(index, 255, 0, 0); }

    void paintGreen(std::string index) { paint(index, 0, 255, 0); }

    void paintBlue(std::string index) { paint(index, 0, 0, 255); }

    void paintWhite(std::string index) { paint(index, 255, 255, 255); }

    void paintOff(std::string index) { paint(index, 0, 0, 0); }

    /// A slider moved: the selected LED takes the mix.
    void mixed() {
        setLed(selected_,
               static_cast<std::uint8_t>(std::clamp(red, 0, 255)),
               static_cast<std::uint8_t>(std::clamp(green, 0, 255)),
               static_cast<std::uint8_t>(std::clamp(blue, 0, 255)));
    }

    void toggle(std::string index) {
        if(auto const ch = toIndex(index, Protocol::channels)) {
            auto const on = state_.pwm[*ch] != 0;
            send(Protocol::SetChannel{.channel = static_cast<std::uint8_t>(*ch),
                                      .pwm     = static_cast<std::uint8_t>(on ? 0 : 255)});
        }
    }

private:
    void paint(std::string const& index,
               std::uint8_t       r,
               std::uint8_t       g,
               std::uint8_t       b) {
        if(auto const i = toIndex(index, Protocol::leds)) {
            selected_ = *i;
            setLed(*i, r, g, b);
            red   = r;
            green = g;
            blue  = b;
            rebuild();
        }
    }

    void setLed(std::size_t  i,
                std::uint8_t r,
                std::uint8_t g,
                std::uint8_t b) {
        send(Protocol::SetLed{.led = static_cast<std::uint8_t>(i), .r = r, .g = g, .b = b});
    }

    void send(Protocol::Command const& command) {
        if(link_) { link_->send(command); }
    }

    void loadSliders() {
        auto const& led = Panel::map[selected_];
        red             = state_.pwm[led.r];
        green           = state_.pwm[led.g];
        blue            = state_.pwm[led.b];
    }

    void linked(bool up) {
        linkText  = up ? "connected" : "no printer socket - is `just log` running?";
        linkClass = up ? "good" : "bad";
        if(!up) { haveState_ = false; }
        rebuild();
    }

    void take(Protocol::State const& s) {
        auto const first = !haveState_;
        state_           = s;
        haveState_       = true;
        if(first) { loadSliders(); }
        rebuild();
    }

    [[nodiscard]] std::string flags(std::size_t channel) const {
        auto const bit = 1U << channel;
        if((state_.open & bit) != 0) { return "open"; }
        if((state_.shorted & bit) != 0) { return "shorted"; }
        return "-";
    }

    void rebuild() {
        modeText = !haveState_   ? "-"
                 : state_.remote ? "set from here"
                                 : "panel test (knobs and buttons)";
        u3Text   = !haveState_ ? "-" : state_.ledsUp ? "answering" : "not answering";

        leds.clear();
        for(std::size_t i = 0; i < Panel::map.size(); ++i) {
            auto const& m = Panel::map[i];
            auto const  r = state_.pwm[m.r];
            auto const  g = state_.pwm[m.g];
            auto const  b = state_.pwm[m.b];

            std::string input;
            if(i < Panel::knobs) {
                input = "count " + std::to_string(state_.knobs[i]);
                if((state_.pressed >> (Panel::buttons + i) & 1U) != 0) { input += " PRESSED"; }
            } else if((state_.pressed >> (i - Panel::knobs) & 1U) != 0) {
                input = "PRESSED";
            }

            leds.push_back(LedRow{
              .index  = std::to_string(i),
              .name   = std::string{m.name},
              .swatch = (r | g | b) == 0 ? std::string{"rgb(40, 40, 40)"} : css(r, g, b),
              .values = std::to_string(r) + " " + std::to_string(g) + " " + std::to_string(b),
              .channels
              = "LED" + std::to_string(m.r) + " " + std::to_string(m.g) + " " + std::to_string(m.b),
              .flags    = flags(m.r) + "/" + flags(m.g) + "/" + flags(m.b),
              .input    = haveState_ ? input : std::string{},
              .rowClass = i == selected_ ? "selected" : ""});
        }

        outputs.clear();
        for(std::size_t ch = 0; ch < Protocol::channels; ++ch) {
            outputs.push_back(
              ChannelCell{.index     = std::to_string(ch),
                          .label     = "LED" + std::to_string(ch) + " " + outputName(ch),
                          .value     = std::to_string(state_.pwm[ch]),
                          .cellClass = state_.pwm[ch] != 0 ? "on" : ""});
        }
        selectedName = "mix for " + std::string{Panel::map[selected_].name};
    }

    std::unique_ptr<Link> link_;
    Protocol::State       state_{};
    bool                  haveState_{};
    std::size_t           selected_{};
};

/// The LED an argument names: its index or its name in Panel::Map (any case).
[[nodiscard]] std::optional<std::size_t> ledByName(std::string_view text) {
    auto const lower = [](std::string_view s) {
        std::string out{s};
        std::ranges::transform(out, out.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return out;
    };
    for(std::size_t i = 0; i < Panel::map.size(); ++i) {
        if(lower(Panel::map[i].name) == lower(text)) { return i; }
    }
    return toIndex(std::string{text}, Panel::map.size());
}

[[nodiscard]] bool parseByte(std::string_view text,
                             std::uint8_t&    out) {
    unsigned value{};
    auto const [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if(ec != std::errc{} || end != text.data() + text.size() || value > 255) { return false; }
    out = static_cast<std::uint8_t>(value);
    return true;
}

/// `--dump [arg ...]`: no screen. Each argument is a command - `<led>=r,g,b` (led: its name
/// from Panel::Map or index), `ch<n>=<pwm>`, `panel` (back to the panel test), `remote` - sent
/// in order; then every State that comes back for two seconds is printed.
int dump(int    argc,
         char** argv) {
    std::vector<Protocol::Command> commands;
    for(int a = 2; a < argc; ++a) {
        std::string_view const arg{argv[a]};
        if(arg == "panel" || arg == "remote") {
            commands.emplace_back(Protocol::Mode{.remote = arg == "remote"});
            continue;
        }
        auto const eq = arg.find('=');
        if(eq == std::string_view::npos) {
            std::fprintf(stderr, "cannot read '%s'\n", argv[a]);
            return 2;
        }
        auto const key   = arg.substr(0, eq);
        auto const value = arg.substr(eq + 1);
        if(key.starts_with("ch")) {
            auto const   ch = toIndex(std::string{key.substr(2)}, Protocol::channels);
            std::uint8_t pwm{};
            if(!ch || !parseByte(value, pwm)) {
                std::fprintf(stderr, "cannot read '%s'\n", argv[a]);
                return 2;
            }
            commands.emplace_back(
              Protocol::SetChannel{.channel = static_cast<std::uint8_t>(*ch), .pwm = pwm});
            continue;
        }
        auto const                  led = ledByName(key);
        std::array<std::uint8_t, 3> rgb{};
        std::size_t                 n{};
        std::size_t                 start{};
        bool                        ok = led.has_value();
        while(ok && n < 3) {
            auto const comma = value.find(',', start);
            auto const part  = value.substr(start,
                                            comma == std::string_view::npos ? std::string_view::npos
                                                                            : comma - start);
            ok               = parseByte(part, rgb[n++]);
            if(comma == std::string_view::npos) { break; }
            start = comma + 1;
        }
        if(!ok || n != 3) {
            std::fprintf(stderr, "cannot read '%s' (<led>=r,g,b)\n", argv[a]);
            return 2;
        }
        commands.emplace_back(Protocol::SetLed{.led = static_cast<std::uint8_t>(*led),
                                               .r   = rgb[0],
                                               .g   = rgb[1],
                                               .b   = rgb[2]});
    }

    std::mutex print;
    Link       link{"",
                    [&](Protocol::State const& s) {
                  std::lock_guard const lock{print};
                  std::printf(
                    "state remote=%d ledsUp=%d knobs=%d/%d/%d pressed=0x%02x open=0x%06x "
                    "shorted=0x%06x pwm",
                    s.remote,
                    s.ledsUp,
                    s.knobs[0],
                    s.knobs[1],
                    s.knobs[2],
                    s.pressed,
                    s.open,
                    s.shorted);
                  for(auto const p : s.pwm) { std::printf(" %u", p); }
                  std::printf("\n");
                  std::fflush(stdout);
                    },
                    [&](bool up) {
                  std::lock_guard const lock{print};
                  std::printf("link %s\n", up ? "up" : "down");
                  std::fflush(stdout);
                    }};
    for(int tries = 0; tries < 20 && !link.connected(); ++tries) {
        std::this_thread::sleep_for(100ms);
    }
    if(!link.connected()) {
        std::fprintf(stderr,
                     "cannot connect to the printer's duplex.0.sock - is `just log` running?\n");
        return 1;
    }
    for(auto const& c : commands) { link.send(c); }
    std::this_thread::sleep_for(2s);
    return 0;
}

}   // namespace

int main(int    argc,
         char** argv) {
    if(argc > 1 && std::string_view{argv[1]} == "--dump") { return dump(argc, argv); }

    auto app = rtxui::Ref<PanelApp>::New();
    app->connect(argc > 1 ? argv[1] : "");
    rtxui::Screen screen(app);
    screen.Loop();
    return 0;
}
