#pragma once
#include "Panel.hpp"
#include "Protocol.hpp"
//

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <kvasir/Util/StaticVector.hpp>
#include <span>
#include <variant>

/// The panel's end of the remote control: Protocol.hpp over duplex channel `Channel` of the log
/// backend, which uc_log_printer bridges to a socket (duplex.0.sock) for tui/. The host can set
/// any LED or output to any colour; the State goes out whenever it has changed.
template<typename Channel>
struct Remote {
    using Frame = std::array<std::uint8_t, Panel::channels>;

    static_assert(Protocol::leds == Panel::map.size() && Protocol::channels == Panel::channels);

    /// `state`: what the panel shows and reads right now (`state.pwm` the frame that went out).
    void turn(Protocol::State const& state) {
        shown_ = state.pwm;
        receive();

        // what could not be written last time goes first: the up buffer takes what fits
        if(!flush()) { return; }
        if(stateWanted_ || state != sent_) {
            stateWanted_ = false;
            sent_        = state;
            send(Protocol::Report{state});
        }
    }

    [[nodiscard]] bool active() const { return active_; }

    [[nodiscard]] Frame const& frame() const { return pwm_; }

private:
    void receive() {
        std::array<std::byte, 32> chunk{};
        auto const                got = Channel::read(chunk);
        for(auto const byte : got) {
            if(in_.size() == in_.max_size()) { in_.clear(); }
            in_.push_back(byte);
        }
        while(!in_.empty()) {
            Protocol::Command command{};
            auto const        result = Protocol::Packager::unpack(in_, command);
            auto const        used   = result ? result->consumed : result.error().consumed;
            in_.erase(in_.begin(), std::next(in_.begin(), static_cast<std::ptrdiff_t>(used)));
            if(!result) {
                if(used == 0) { break; }
                continue;
            }
            std::visit([&](auto const& c) { run(c); }, command);
        }
    }

    /// The host takes the LEDs over from what is shown, so the others stay as they were.
    void takeOver() {
        if(!active_) {
            pwm_    = shown_;
            active_ = true;
        }
    }

    void run(Protocol::SetLed const& set) {
        if(set.led >= Panel::map.size()) { return; }
        takeOver();
        auto const& led = Panel::map[set.led];
        pwm_[led.r]     = set.r;
        pwm_[led.g]     = set.g;
        pwm_[led.b]     = set.b;
    }

    void run(Protocol::SetChannel const& set) {
        if(set.channel >= pwm_.size()) { return; }
        takeOver();
        pwm_[set.channel] = set.pwm;
    }

    void run(Protocol::Mode const& mode) {
        if(mode.remote) {
            takeOver();
        } else {
            active_ = false;
        }
    }

    void run(Protocol::Get const&) { stateWanted_ = true; }

    void send(Protocol::Report const& report) {
        out_.clear();
        outSent_ = 0;
        if(!Protocol::Packager::pack(out_, report)) { out_.clear(); }
        static_cast<void>(flush());
    }

    /// True when nothing is waiting to go out any more.
    [[nodiscard]] bool flush() {
        auto const pending = std::span<std::byte const>{out_}.subspan(outSent_);
        auto const rest    = Channel::write(pending);
        // nobody listening (no debugger): drop it rather than wait for ever
        if(rest.size() == pending.size() && !pending.empty() && ++stalled_ > 10'000U) {
            out_.clear();
            outSent_     = 0;
            stalled_     = 0;
            stateWanted_ = true;
        }
        if(rest.size() != pending.size()) { stalled_ = 0; }
        outSent_ += pending.size() - rest.size();
        return outSent_ == out_.size();
    }

    Kvasir::StaticVector<std::byte, 96> in_;
    Kvasir::StaticVector<std::byte, 96> out_;
    std::size_t                         outSent_{};
    std::uint32_t                       stalled_{};
    bool                                stateWanted_{true};
    bool                                active_{};
    Frame                               pwm_{};
    Frame                               shown_{};
    Protocol::State                     sent_{};
};
