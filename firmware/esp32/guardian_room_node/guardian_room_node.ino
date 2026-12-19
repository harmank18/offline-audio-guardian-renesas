// ESP32-WROOM room node: runs its own Wi-Fi access point, the RA6E2's DA16600 joins it and
// sends the room state as UDP packets. A wire into GPIO16 (UART2 RX) works as a fallback.
// fan servo GPIO18, curtain servo GPIO19 (both 360 deg continuous), relay GPIO23, yellow light LED GPIO22, red alarm LED GPIO21, status LED GPIO2
// servos are MG996R on their own 5-6V supply, grounds tied together
// phone dashboard: join the AudioGuardian Wi-Fi and open http://192.168.4.1
#include <Arduino.h>
#include <string.h>
#include <stdlib.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
// ---- types and shared settings (was guardian_types.h) ----
#include <stdint.h>
#ifndef ESP_ARDUINO_VERSION_MAJOR
#include <esp_arduino_version.h>
#endif
#ifndef ESP_ARDUINO_VERSION_MAJOR
#define ESP_ARDUINO_VERSION_MAJOR 2
#endif

// types used in function signatures live here because the arduino ide puts its
// auto prototypes right after the includes
struct Room { int fan, ccw, light, curtain, motor, emergency; };
struct Ramp { int pin, ch, deg, target; uint32_t next_ms; };
struct LogItem { uint32_t ms; char text[48]; };

// keep these the same as app_config.h on the RA6E2
#define GUARDIAN_SSID  "AudioGuardian"
#define GUARDIAN_PASS  "guardian123"
#define GUARDIAN_PORT  5005
// ---- end of types ----

static const int PIN_LINK_RX       = 16;
static const int PIN_LINK_TX       = 17;
static const int PIN_FAN_SERVO     = 18;
static const int PIN_CURTAIN_SERVO = 19;
static const int PIN_RELAY         = 23;
static const int PIN_LED           = 22;
static const int PIN_ALARM         = 21;   // red alarm led (+330 ohm), flashes in an emergency
static const int PIN_STATUS        = 2;    // blue led on most DevKit boards

static const bool RELAY_ACTIVE_HIGH  = true;   // a lot of relay modules are active low, flip if needed
static const bool LED_ACTIVE_HIGH    = true;
static const bool ALARM_ACTIVE_HIGH  = true;

// Both servos here are 360 deg (continuous rotation): the pulse sets speed and direction, not angle.
// Fan: speed 0-3 and direction come straight from the room state.
static const bool FAN_CONTINUOUS    = true;
static const int  FAN_DEG_PER_STEP  = 25;     // only used if FAN_CONTINUOUS is false (positional servo)
static const int  FAN_STOP_US       = 1500;   // trim (e.g. 1490 or 1510) if the fan creeps when it should be still
static const int  FAN_STEP_US[4]    = { 0, 120, 250, 400 };

// Curtain: a 360 servo can't go to an angle, so it winds for a set time to open or close.
// The node keeps track of where the curtain is, so a reversal half way is handled.
// Power up with the curtain closed.
static const bool     CURTAIN_CONTINUOUS = true;
static const int      CURTAIN_STOP_US    = 1500;  // trim if it creeps when it should be still
static const int      CURTAIN_SPEED_US   = 200;   // winding speed (pulse offset from stop)
static const int      CURTAIN_DIR        = 1;     // set to -1 if "open" winds the wrong way
static const uint32_t CURTAIN_TRAVEL_MS  = 5000;  // how long it winds for "yes" (open) or "no" (close)
static const int      CURTAIN_CLOSED_DEG = 10;    // only used if CURTAIN_CONTINUOUS is false
static const int      CURTAIN_OPEN_DEG   = 100;

static const int  SERVO_STEP_MS = 8;         // ramp 1 deg per step, the MG996R pulls a lot of current if it jumps
static const int  SERVO_MIN_US = 500;
static const int  SERVO_MAX_US = 2500;

static const uint32_t LINK_TIMEOUT_MS = 3000;

static const int SERVO_HZ = 50, SERVO_BITS = 14;
static const int CH_FAN = 0, CH_CURTAIN = 1;

static WiFiUDP udp;

// where the DA16600 talks from (learned from its packets), so the phone's commands can go back
static IPAddress da_ip;
static uint16_t  da_port = 0;
static bool      da_known = false;

// recent '#' log lines from the RA6E2 and its latest stats, for the dashboard
static const int LOG_N = 8;
static LogItem logs[LOG_N];
static int log_head = 0, log_count = 0;
static unsigned long st_inf = 0, st_feat = 0, st_ovr = 0, st_fs = 0;
static int st_lvl = 0;

static void log_add(const char *t)
{
    LogItem &e = logs[log_head];
    size_t i = 0;
    for (; t[i] && i < sizeof e.text - 1; i++) e.text[i] = (t[i] == '"' || t[i] == '\\') ? '\'' : t[i];
    e.text[i] = 0;
    e.ms = millis();
    log_head = (log_head + 1) % LOG_N;
    if (log_count < LOG_N) log_count++;
}

static void servo_attach(int pin, int ch)
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    (void)ch;
    ledcAttach(pin, SERVO_HZ, SERVO_BITS);
#else
    ledcSetup(ch, SERVO_HZ, SERVO_BITS);
    ledcAttachPin(pin, ch);
#endif
}

static void servo_write_us(int pin, int ch, int us)
{
    uint32_t duty = (uint32_t)us * ((1u << SERVO_BITS) - 1u) / (1000000u / SERVO_HZ);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    (void)ch;
    ledcWrite(pin, duty);
#else
    (void)pin;
    ledcWrite(ch, duty);
#endif
}

static int deg_to_us(int deg)
{
    if (deg < 0) deg = 0;
    if (deg > 180) deg = 180;
    return SERVO_MIN_US + (SERVO_MAX_US - SERVO_MIN_US) * deg / 180;
}

static Room room = { 0, 0, 0, 0, 0, 0 };
static bool link_ok = false;
static uint32_t last_frame_ms = 0;
static Ramp fan_ramp     = { PIN_FAN_SERVO,     CH_FAN,     90, 90, 0 };
static Ramp curtain_ramp = { PIN_CURTAIN_SERVO, CH_CURTAIN, CURTAIN_CLOSED_DEG, CURTAIN_CLOSED_DEG, 0 };

static void ramp_tick(Ramp &r)
{
    if (r.deg == r.target || (int32_t)(millis() - r.next_ms) < 0) return;
    r.deg += (r.target > r.deg) ? 1 : -1;
    servo_write_us(r.pin, r.ch, deg_to_us(r.deg));
    r.next_ms = millis() + SERVO_STEP_MS;
}

// continuous-rotation curtain: position estimated in ms of winding, 0 = closed
static int32_t  cur_pos_ms = 0, cur_target_ms = 0;
static int      cur_dir_now = 0;
static uint32_t cur_last_ms = 0;

static void curtain_tick()
{
    if (!CURTAIN_CONTINUOUS) { ramp_tick(curtain_ramp); return; }
    uint32_t now = millis();
    int32_t dt = (int32_t)(now - cur_last_ms);
    cur_last_ms = now;
    if (cur_dir_now) {
        int32_t before = cur_pos_ms;
        cur_pos_ms += cur_dir_now * dt;
        if (cur_dir_now > 0 && before < cur_target_ms && cur_pos_ms >= cur_target_ms) cur_pos_ms = cur_target_ms;
        if (cur_dir_now < 0 && before > cur_target_ms && cur_pos_ms <= cur_target_ms) cur_pos_ms = cur_target_ms;
        if (cur_pos_ms < 0) cur_pos_ms = 0;
        if (cur_pos_ms > (int32_t)CURTAIN_TRAVEL_MS) cur_pos_ms = (int32_t)CURTAIN_TRAVEL_MS;
    }
    int want = (cur_target_ms > cur_pos_ms) ? 1 : (cur_target_ms < cur_pos_ms) ? -1 : 0;
    if (want != cur_dir_now) {
        cur_dir_now = want;
        // when the move is done, stop sending pulses at all: a 360 servo then stops dead
        // instead of creeping because its stop point isn't exactly CURTAIN_STOP_US
        servo_write_us(PIN_CURTAIN_SERVO, CH_CURTAIN, want ? CURTAIN_STOP_US + want * CURTAIN_DIR * CURTAIN_SPEED_US : 0);
    }
}

static void apply_outputs()
{
    bool safe = !link_ok || room.emergency;   // lost link or emergency -> fan off, relay open
    int fan = safe ? 0 : room.fan;
    if (fan < 0) fan = 0;
    if (fan > 3) fan = 3;

    if (FAN_CONTINUOUS) {
        int off = FAN_STEP_US[fan];
        // speed 0 sends no pulses at all, so the fan can't creep
        servo_write_us(PIN_FAN_SERVO, CH_FAN, fan == 0 ? 0 : (room.ccw ? FAN_STOP_US - off : FAN_STOP_US + off));
    } else {
        fan_ramp.target = 90 + (room.ccw ? -FAN_DEG_PER_STEP : FAN_DEG_PER_STEP) * fan;
    }

    bool motor = !safe && room.motor;
    digitalWrite(PIN_RELAY, (motor == RELAY_ACTIVE_HIGH) ? HIGH : LOW);
    digitalWrite(PIN_LED, ((room.light != 0) == LED_ACTIVE_HIGH) ? HIGH : LOW);
    if (CURTAIN_CONTINUOUS) cur_target_ms = room.curtain ? (int32_t)CURTAIN_TRAVEL_MS : 0;
    else                    curtain_ramp.target = room.curtain ? CURTAIN_OPEN_DEG : CURTAIN_CLOSED_DEG;
}

static bool parse_frame(const char *line)
{
    if (line[0] != '$') return false;
    const char *star = strchr(line, '*');
    if (!star || strlen(star) < 3) return false;
    uint8_t x = 0;
    for (const char *p = line + 1; p < star; p++) x ^= (uint8_t)*p;
    if ((uint8_t)strtoul(star + 1, nullptr, 16) != x) return false;
    if (line[1] != 'S' || line[2] != ',') return false;

    int v[6];
    const char *p = line + 3;
    for (int i = 0; i < 6; i++) {
        char *end;
        long n = strtol(p, &end, 10);
        if (end == p) return false;
        v[i] = (int)n;
        p = end;
        if (i < 5) { if (*p != ',') return false; p++; }
    }
    room = { v[0], v[1], v[2], v[3], v[4], v[5] };
    return true;
}

static void handle_line(char *line)
{
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    if (line[0] == '#') {
        if (!strncmp(line, "#stats ", 7)) {    // board health every 5 s, kept for the dashboard only
            sscanf(line + 7, "inf=%lu feat=%lu ovr=%lu fs=%lu lvl=%d", &st_inf, &st_feat, &st_ovr, &st_fs, &st_lvl);
        } else {
            Serial.println(line);              // log text from the RA6E2 (self-test, heard words, phone)
            log_add(line + 1);
        }
    } else if (parse_frame(line)) {
        bool changed = !link_ok;
        last_frame_ms = millis();
        link_ok = true;
        apply_outputs();
        static Room shown = { -1, -1, -1, -1, -1, -1 };
        if (changed || memcmp(&shown, &room, sizeof room) != 0) {
            shown = room;
            Serial.printf("state: fan %d %s | light %d | curtain %d | motor %d | emergency %d\n",
                          room.fan, room.ccw ? "CCW" : "CW", room.light, room.curtain,
                          room.motor, room.emergency);
        }
    } else if (line[0]) {
        Serial.printf("bad frame: %s\n", line);
    }
}

static void poll_udp()
{
    int len = udp.parsePacket();
    if (len <= 0) return;
    char buf[128];
    int n = udp.read((uint8_t *)buf, sizeof(buf) - 1);
    if (n <= 0) return;
    buf[n] = 0;
    da_ip = udp.remoteIP();
    da_port = udp.remotePort();
    da_known = true;
    handle_line(buf);
}

static char rx_line[96];
static size_t rx_len = 0;

static void poll_uart()
{
    while (Serial2.available()) {
        char ch = (char)Serial2.read();
        if (ch == '\r') continue;
        if (ch != '\n') {
            if (rx_len < sizeof(rx_line) - 1) rx_line[rx_len++] = ch;
            continue;
        }
        rx_line[rx_len] = 0;
        handle_line(rx_line);
        rx_len = 0;
    }
}

static void indicators_tick()
{
    uint32_t t = millis();
    // red alarm led flashes in an emergency; status led: fast blink = emergency, slow = no link, solid = ok
    bool alarm = room.emergency && ((t / 200) & 1);
    digitalWrite(PIN_ALARM, (alarm == ALARM_ACTIVE_HIGH) ? HIGH : LOW);
    bool led;
    if (link_ok && room.emergency) led = (t / 125) & 1;
    else if (!link_ok)             led = (t / 500) & 1;
    else                           led = true;
    digitalWrite(PIN_STATUS, led ? HIGH : LOW);
}

// ---------------- phone dashboard ----------------
// The phone joins the AudioGuardian Wi-Fi and opens http://192.168.4.1
// GET /    the page          GET /s   live state as JSON
// GET /c?k=N   sends command N to the RA6E2 (via the DA16600), which applies it like a
//              voice command and sends the new state back, so everything stays in step.
// N is the RA6E2's cmd_t: 1 fan+, 2 fan-, 3 fan left, 4 fan right, 5 light on, 6 light off,
//                         7 curtain open, 8 curtain close, 9 emergency stop, 10 go / clear

static WebServer server(80);

static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0a0f1d"><title>Audio Guardian</title>
<style>
:root{--bg:#0a0f1d;--c1:#18223b;--c2:#111a2d;--ln:#243150;--tx:#eaf0fb;--mu:#8b97b4;--ac:#5b8cff;--ok:#2fd39a;--am:#ffb547;--rd:#ff4d5e}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:radial-gradient(900px 500px at 50% -180px,#1c2a5c 0%,var(--bg) 70%);background-color:var(--bg);color:var(--tx);font:15px/1.35 -apple-system,system-ui,"Segoe UI",Roboto,sans-serif;min-height:100vh}
.w{max-width:520px;margin:0 auto;padding:18px 16px 36px}
header{display:flex;align-items:center;justify-content:space-between;margin:2px 0 16px}
.brand{display:flex;gap:11px;align-items:center}
.logo{width:38px;height:38px;border-radius:12px;background:linear-gradient(135deg,#5b8cff,#8a5bff);display:grid;place-items:center;box-shadow:0 6px 20px #5b8cff44}
h1{font-size:19px;margin:0}.sub{color:var(--mu);font-size:12px;margin-top:1px}
.pill{display:flex;align-items:center;gap:7px;padding:7px 11px;border-radius:99px;background:var(--c2);border:1px solid var(--ln);font-size:12.5px;font-weight:600;white-space:nowrap}
.dot{width:8px;height:8px;border-radius:50%;background:var(--rd)}
.pill.on .dot{background:var(--ok);animation:p 2s infinite}
@keyframes p{0%{box-shadow:0 0 0 0 #2fd39a77}70%{box-shadow:0 0 0 8px #2fd39a00}100%{box-shadow:0 0 0 0 #2fd39a00}}
.card{background:linear-gradient(180deg,var(--c1),var(--c2));border:1px solid var(--ln);border-radius:20px;padding:16px;margin-bottom:12px;transition:background .3s,border-color .3s,box-shadow .3s}
.g{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin-bottom:12px}.g .card{margin:0}
.l{color:var(--mu);font-size:11.5px;font-weight:700;letter-spacing:.7px;text-transform:uppercase}
.v{font-size:21px;font-weight:700;margin-top:3px}
.row{display:flex;align-items:center;justify-content:space-between;gap:12px}
button{font:inherit;font-weight:650;color:var(--tx);background:#1e2946;border:1px solid #2d3b62;border-radius:14px;padding:12px 8px;width:100%;cursor:pointer;transition:transform .08s,background .2s,opacity .2s,border-color .2s}
button:active{transform:scale(.96)}button:disabled{opacity:.32;pointer-events:none}
.seg{display:flex;gap:8px;margin-top:12px}.seg .sel{background:var(--ac);border-color:var(--ac);color:#fff}
.ban{display:none;margin-bottom:12px;padding:11px 14px;border-radius:14px;background:#3a1d27;border:1px solid #6b2a3a;color:#ffd5da;font-size:13.5px}
.ban.show{display:block}
.emg .v{font-size:19px}
.sos{margin-top:12px;background:linear-gradient(180deg,#ff5d6c,#e23a4c);border:0;color:#fff;font-size:16px;letter-spacing:.5px;padding:15px;box-shadow:0 8px 24px #ff4d5e44}
.emg.alert{background:linear-gradient(180deg,#5a1622,#3a1019);border-color:#ff4d5e;animation:a 1.2s infinite}
@keyframes a{50%{box-shadow:0 0 0 6px #ff4d5e33}}
.emg.alert .sos{background:linear-gradient(180deg,#35e0a6,#1fb884);box-shadow:0 8px 24px #2fd39a44}
.tile{cursor:pointer;user-select:none}
.ico{width:40px;height:40px;border-radius:13px;display:grid;place-items:center;background:#ffffff0d;transition:background .3s,box-shadow .3s}
.lit .ico{background:#ffb54733;box-shadow:0 0 26px #ffb54766}.lit .ico svg{stroke:var(--am)}
.lit{border-color:#7a5a24}
.tg{width:44px;height:26px;border-radius:99px;background:#2a3554;position:relative;transition:background .25s;flex:none}
.tg:after{content:"";position:absolute;top:3px;left:3px;width:20px;height:20px;border-radius:50%;background:#fff;transition:left .25s}
.lit .tg{background:var(--am)}.lit .tg:after{left:21px}
.fan{display:flex;align-items:center;gap:16px}
.rotor{width:84px;height:84px;flex:none;border-radius:50%;background:#ffffff08;display:grid;place-items:center}
.rotor svg{animation:spin 1s linear infinite;animation-play-state:paused}
@keyframes spin{to{transform:rotate(360deg)}}
.bars{display:flex;gap:5px;margin-top:8px}.bars i{width:26px;height:7px;border-radius:4px;background:#2a3554;transition:background .25s}.bars i.f{background:var(--ac)}
.pm{display:flex;gap:8px;margin-top:12px}
.st{display:grid;grid-template-columns:1fr 1fr;gap:10px 14px;margin-top:10px}.st div{font-size:13px;color:var(--mu)}.st b{display:block;color:var(--tx);font-size:16px;margin-top:1px}
.log{margin-top:8px}.it{display:flex;align-items:center;gap:10px;padding:9px 0;border-top:1px solid #ffffff0d;font-size:14px}.it:first-child{border-top:0}
.tag{font-size:10.5px;font-weight:800;letter-spacing:.6px;padding:3px 7px;border-radius:7px;background:#5b8cff26;color:#9db8ff;flex:none}
.tag.ph{background:#8a5bff26;color:#c4abff}.tag.bd{background:#ffffff12;color:var(--mu)}
.ago{margin-left:auto;color:var(--mu);font-size:12px;flex:none}.empty{color:var(--mu);font-size:13.5px;padding:6px 0}
.foot{text-align:center;color:var(--mu);font-size:12px;margin-top:18px}
.toast{position:fixed;left:50%;bottom:24px;transform:translateX(-50%) translateY(80px);background:#1e2946;border:1px solid #2d3b62;padding:11px 16px;border-radius:14px;font-size:14px;transition:transform .3s,opacity .3s;opacity:0;pointer-events:none;box-shadow:0 10px 30px #0008}
.toast.show{transform:translateX(-50%) translateY(0);opacity:1}
</style></head><body><div class="w">
<header><div class="brand"><div class="logo"><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2.2" stroke-linecap="round"><rect x="9" y="3" width="6" height="11" rx="3"/><path d="M5 11a7 7 0 0 0 14 0M12 18v3"/></svg></div>
<div><h1>Audio Guardian</h1><div class="sub">Offline voice control &middot; RA6E2</div></div></div>
<div class="pill" id="pill"><span class="dot"></span><span id="pillT">Connecting</span></div></header>
<div class="ban" id="ban">The voice board isn't connected. Controls unlock when it rejoins.</div>

<div class="card emg" id="emg"><div class="row"><div><div class="l">Safety</div><div class="v" id="emgT">All clear</div></div>
<svg width="30" height="30" viewBox="0 0 24 24" fill="none" stroke="#ff7b88" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3l9 16H3z"/><path d="M12 10v4M12 17h.01"/></svg></div>
<button class="sos" id="sos">EMERGENCY STOP</button></div>

<div class="g">
<div class="card tile" id="light"><div class="row"><div class="ico"><svg width="22" height="22" viewBox="0 0 24 24" fill="none" stroke="#c9d3ea" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M9 18h6M10 21h4M12 3a6 6 0 0 0-4 10.5c.8.8 1.3 1.6 1.5 2.5h5c.2-.9.7-1.7 1.5-2.5A6 6 0 0 0 12 3z"/></svg></div><div class="tg"></div></div>
<div class="l" style="margin-top:14px">Light</div><div class="v" id="lightV">Off</div><div class="sub" style="margin-top:8px">Tap to switch</div></div>

<div class="card"><div class="row"><div class="ico"><svg width="22" height="22" viewBox="0 0 24 24" fill="none" stroke="#c9d3ea" stroke-width="2" stroke-linecap="round"><path d="M3 4h18M5 4v16M19 4v16M9 4c0 6-2 10-4 16M15 4c0 6 2 10 4 16"/></svg></div></div>
<div class="l" style="margin-top:14px">Curtain</div><div class="v" id="curV">Closed</div>
<div class="seg"><button id="cO">Open</button><button id="cC">Close</button></div></div>
</div>

<div class="card"><div class="fan"><div class="rotor"><svg id="rot" width="58" height="58" viewBox="0 0 24 24" fill="none" stroke="#9db8ff" stroke-width="1.8" stroke-linejoin="round"><circle cx="12" cy="12" r="2"/><path d="M12 10c0-4 1-7 3-7s2 4-1 7M14 12c4 0 7 1 7 3s-4 2-7-1M12 14c0 4-1 7-3 7s-2-4 1-7M10 12c-4 0-7-1-7-3s4-2 7 1"/></svg></div>
<div style="flex:1"><div class="l">Fan</div><div class="v" id="fanV">Off</div><div class="bars"><i></i><i></i><i></i></div></div></div>
<div class="pm"><button id="fD">&minus; Slower</button><button id="fU">Faster +</button></div>
<div class="seg"><button id="fL">&#8634; Left</button><button id="fR">Right &#8635;</button></div></div>

<div class="g">
<div class="card"><div class="l">Motor</div><div class="v" id="motV">Stopped</div><div class="seg"><button id="go">Start</button></div></div>
<div class="card"><div class="l">On-chip AI</div><div class="v" id="infV">&ndash;</div><div class="sub" id="ovrV" style="margin-top:6px">per inference</div></div>
</div>

<div class="card"><div class="row"><div class="l">Recent activity</div></div><div class="log" id="log"><div class="empty">Nothing yet. Say a command.</div></div></div>

<div class="card"><div class="l">Board health</div><div class="st">
<div>MFCC / frame<b id="dF">&ndash;</b></div><div>Mic sample rate<b id="dS">&ndash;</b></div>
<div>Mic level<b id="dL">&ndash;</b></div><div>Last heartbeat<b id="dH">&ndash;</b></div>
<div>Buffer overruns<b id="dO">&ndash;</b></div><div>Room node uptime<b id="dU">&ndash;</b></div></div></div>

<div class="foot">Connected to AudioGuardian &middot; no internet needed</div></div>
<div class="toast" id="toast"></div>
<script>
const $=i=>document.getElementById(i);let S=null,tt;
function toast(m){const t=$('toast');t.textContent=m;t.classList.add('show');clearTimeout(tt);tt=setTimeout(()=>t.classList.remove('show'),2200)}
async function cmd(k){if(navigator.vibrate)navigator.vibrate(12);try{const r=await fetch('/c?k='+k,{cache:'no-store'});if(!r.ok)toast('Voice board not connected')}catch(e){toast('Lost connection to the room node')}setTimeout(poll,120);setTimeout(poll,450)}
function ago(s){return s<60?s+'s':s<3600?Math.floor(s/60)+'m':Math.floor(s/3600)+'h'}
function esc(t){return t.replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]))}
function item(e){let t=e[1],tag='bd',lab='BOARD',m;
 if((m=t.match(/^heard (\S+) (\d+)%/))){tag='';lab='VOICE';t=m[1].replace(/_/g,'').toUpperCase()+' <span style="color:#8b97b4">'+m[2]+'%</span>'}
 else if((m=t.match(/^phone (.+)/))){tag='ph';lab='PHONE';t=esc(m[1])}else t=esc(t);
 return '<div class="it"><span class="tag '+tag+'">'+lab+'</span><span>'+t+'</span><span class="ago">'+ago(e[0])+'</span></div>'}
function draw(){const on=S&&S.link,em=S&&S.em;
 $('pill').classList.toggle('on',!!on);$('pillT').textContent=!S?'No room node':on?'Live':'Board offline';
 $('ban').classList.toggle('show',!!S&&!on);
 document.querySelectorAll('button').forEach(b=>b.disabled=!on||(em&&b.id!=='sos'));
 if(!S)return;
 $('emg').classList.toggle('alert',!!em);$('emgT').textContent=em?'EMERGENCY ACTIVE':'All clear';$('sos').textContent=em?'CLEAR EMERGENCY':'EMERGENCY STOP';
 $('light').classList.toggle('lit',!!S.light);$('lightV').textContent=S.light?'On':'Off';
 $('curV').textContent=S.cur?'Open':'Closed';$('cO').classList.toggle('sel',!!S.cur);$('cC').classList.toggle('sel',!S.cur);
 $('fanV').textContent=S.fan?('Speed '+S.fan+(S.ccw?' \u00b7 left':' \u00b7 right')):'Off';
 document.querySelectorAll('.bars i').forEach((b,i)=>b.classList.toggle('f',i<S.fan));
 const r=$('rot');r.style.animationPlayState=S.fan?'running':'paused';r.style.animationDuration=[1,1.4,.8,.45][S.fan]+'s';r.style.animationDirection=S.ccw?'reverse':'normal';
 $('fL').classList.toggle('sel',!!S.ccw);$('fR').classList.toggle('sel',!S.ccw);
 $('motV').textContent=S.mot?'Running':'Stopped';$('go').classList.toggle('sel',!!S.mot);
 const st=S.st;$('infV').textContent=st.inf?(st.inf/1000).toFixed(1)+' ms':'\u2013';$('ovrV').textContent=st.inf?'per inference \u00b7 '+st.ovr+' overruns':'waiting for board stats';
 $('dF').textContent=st.feat?(st.feat/1000).toFixed(1)+' ms':'\u2013';$('dS').textContent=st.fs?st.fs+' Hz':'\u2013';
 $('dL').textContent=st.inf?st.lvl+' dB':'\u2013';$('dO').textContent=st.inf?st.ovr:'\u2013';
 $('dH').textContent=S.age<0?'never':(S.age/1000).toFixed(1)+' s ago';$('dU').textContent=ago(S.up);
 $('log').innerHTML=S.log.length?S.log.map(item).join(''):'<div class="empty">Nothing yet. Say a command.</div>'}
async function poll(){try{const r=await fetch('/s',{cache:'no-store'});S=await r.json()}catch(e){S=null}draw()}
$('sos').onclick=()=>cmd(S&&S.em?10:9);$('light').onclick=()=>{if(S&&S.link&&!S.em)cmd(S.light?6:5)};
$('cO').onclick=()=>cmd(7);$('cC').onclick=()=>cmd(8);$('fU').onclick=()=>cmd(1);$('fD').onclick=()=>cmd(2);
$('fL').onclick=()=>cmd(3);$('fR').onclick=()=>cmd(4);$('go').onclick=()=>cmd(10);
poll();setInterval(poll,700);
</script></body></html>)HTML";

static void send_cmd(int k)
{
    char body[16], frame[24];
    uint8_t x = 0;
    snprintf(body, sizeof body, "C,%d", k);
    for (const char *p = body; *p; p++) x ^= (uint8_t)*p;
    snprintf(frame, sizeof frame, "$%s*%02X\n", body, x);
    udp.beginPacket(da_ip, da_port);
    udp.print(frame);
    udp.endPacket();
    Serial.printf("phone -> board: %s", frame);
}

static void web_state()
{
    char js[1400];
    int n = snprintf(js, sizeof js,
        "{\"link\":%d,\"age\":%ld,\"fan\":%d,\"ccw\":%d,\"light\":%d,\"cur\":%d,\"mot\":%d,\"em\":%d,"
        "\"up\":%lu,\"st\":{\"inf\":%lu,\"feat\":%lu,\"ovr\":%lu,\"fs\":%lu,\"lvl\":%d},\"log\":[",
        link_ok ? 1 : 0, last_frame_ms ? (long)(millis() - last_frame_ms) : -1L,
        room.fan, room.ccw, room.light, room.curtain, room.motor, room.emergency,
        (unsigned long)(millis() / 1000), st_inf, st_feat, st_ovr, st_fs, st_lvl);
    for (int i = 0; i < log_count && n < (int)sizeof js - 80; i++) {
        const LogItem &e = logs[(log_head - 1 - i + LOG_N) % LOG_N];
        n += snprintf(js + n, sizeof js - n, "%s[%lu,\"%s\"]", i ? "," : "",
                      (unsigned long)((millis() - e.ms) / 1000), e.text);
    }
    snprintf(js + n, sizeof js - n, "]}");
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", js);
}

static void web_cmd()
{
    int k = server.arg("k").toInt();
    if (k < 1 || k > 10) { server.send(400, "application/json", "{\"ok\":0,\"why\":\"bad command\"}"); return; }
    if (!link_ok || !da_known) { server.send(503, "application/json", "{\"ok\":0,\"why\":\"board not connected\"}"); return; }
    send_cmd(k);
    server.send(200, "application/json", "{\"ok\":1}");
}

static void web_begin()
{
    server.on("/", []() { server.send_P(200, "text/html", PAGE); });
    server.on("/s", web_state);
    server.on("/c", web_cmd);
    server.onNotFound([]() { server.sendHeader("Location", "/"); server.send(302, "text/plain", ""); });
    server.begin();
}

void setup()
{
    Serial.begin(115200);
    Serial2.begin(115200, SERIAL_8N1, PIN_LINK_RX, PIN_LINK_TX);

    pinMode(PIN_RELAY, OUTPUT);
    pinMode(PIN_LED, OUTPUT);
    pinMode(PIN_ALARM, OUTPUT);
    pinMode(PIN_STATUS, OUTPUT);
    servo_attach(PIN_FAN_SERVO, CH_FAN);
    servo_attach(PIN_CURTAIN_SERVO, CH_CURTAIN);
    if (CURTAIN_CONTINUOUS) servo_write_us(PIN_CURTAIN_SERVO, CH_CURTAIN, 0);   // no pulses = stopped
    else                    servo_write_us(PIN_CURTAIN_SERVO, CH_CURTAIN, deg_to_us(curtain_ramp.deg));
    cur_last_ms = millis();
    if (FAN_CONTINUOUS) servo_write_us(PIN_FAN_SERVO, CH_FAN, 0);
    else                servo_write_us(PIN_FAN_SERVO, CH_FAN, deg_to_us(fan_ramp.deg));
    apply_outputs();

    // own access point, no router and no internet involved
    WiFi.mode(WIFI_AP);
    WiFi.softAP(GUARDIAN_SSID, GUARDIAN_PASS);
    udp.begin(GUARDIAN_PORT);
    web_begin();

    Serial.printf("guardian room node: AP '%s' at %s, UDP port %d, UART fallback on GPIO%d\n",
                  GUARDIAN_SSID, WiFi.softAPIP().toString().c_str(), GUARDIAN_PORT, PIN_LINK_RX);
    Serial.printf("phone dashboard: join '%s' (password %s), open http://%s\n",
                  GUARDIAN_SSID, GUARDIAN_PASS, WiFi.softAPIP().toString().c_str());
}

void loop()
{
    server.handleClient();
    poll_udp();
    poll_uart();

    if (link_ok && millis() - last_frame_ms > LINK_TIMEOUT_MS) {
        link_ok = false;
        apply_outputs();
        Serial.println("link lost -> fail-safe (fan stop, motor off)");
    }

    if (!FAN_CONTINUOUS) ramp_tick(fan_ramp);
    curtain_tick();
    indicators_tick();
}
