#include "PluginProcessor.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <set>

#include "NameFont.h"
#include "PluginEditor.h"
#include "a4000.hpp"
#include "aieb1.hpp"

namespace fs = std::filesystem;

namespace aseries {

namespace {
constexpr double kCpuHz = 28000000.0;
constexpr double kSlice = 0.001;                       // machine time run between two looks at the inputs (1 ms)
constexpr int64_t kEepromFlushDelayMs = EepromSync::kDefaultDelayMs;   // ~2-2.5 s via the 500 ms keeper tick once not fast-loading
int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::string utf8(const juce::String& s) { return s.toStdString(); }
fs::path path_of(const juce::File& f) { return u8path(f.getFullPathName().toStdString()); }

// key codes as build/aseries's panel names them: F1..F6, COMMAND, ASSIGNABLE, AUDITION, PLAY, EDIT, REC, DISK, UTILITY, KNOB1..5
void key_pos(int code, int& row, int& bit)
{
    if (code < 8) { row = 0; bit = code; }
    else if (code < 14) { row = 1; bit = code - 8; }
    else { row = 2; bit = code - 14; }
}

// MIDI OUT bytes -> whole messages (running status, SysEx)
struct MidiParser {
    std::vector<uint8_t> msg;
    uint8_t status = 0;
    int need = 0;
    bool sysex = false;
    static int data_bytes(uint8_t s)
    {
        if (s < 0xF0) { const uint8_t h = s & 0xF0; return h == 0xC0 || h == 0xD0 ? 1 : 2; }
        if (s == 0xF1 || s == 0xF3) return 1;
        if (s == 0xF2) return 2;
        return 0;
    }
    template <class F> void feed(uint8_t b, F&& out)
    {
        if (b >= 0xF8) { out(&b, 1); return; }                     // real time: anywhere
        if (sysex) {
            msg.push_back(b);
            if (b == 0xF7) { out(msg.data(), int(msg.size())); msg.clear(); sysex = false; }
            else if (b & 0x80) { msg.clear(); sysex = false; }       // broken SysEx: drop it, take the status below
            else return;
        }
        if (b == 0xF0) { sysex = true; msg.assign(1, b); return; }
        if (b & 0x80) {
            status = b < 0xF0 ? b : 0;
            need = data_bytes(b);
            msg.assign(1, b);
            if (need == 0) { if (b != 0xF7) out(msg.data(), 1); msg.clear(); }
            return;
        }
        if (msg.empty()) { if (!status) return; msg.assign(1, status); need = data_bytes(status); }
        msg.push_back(b);
        if (int(msg.size()) == need + 1) { out(msg.data(), int(msg.size())); msg.clear(); }
    }
};
}  // namespace

struct Processor::Engine {
    std::unique_ptr<a4000::Board> board;
    double machine_s = 0;
    uint64_t disk_seen = 0;                            // Board::disk_bytes at the last look
    double disk_until = -1;                            // machine time until which a disk counts as at work
    double disk_last = -1;                             // machine time of the disk's last byte
    uint64_t disk_burst = 0;                           // bytes since the disk started (it counts as at work from 16 KB on)
    int enc_q[5] = {};
    double enc_next = 0;                               // machine time of the next encoder step (the panel task reads every ~5.7 ms)
    uint64_t knob_release[5] = {};
    std::vector<float> fifo;                           // 44.1 kHz, interleaved stereo, not yet played
    AdcIn adc;                                         // the host's audio input to the A/D converter's 44.1 kHz
    std::vector<int16_t> in_pcm;
    juce::LagrangeInterpolator interp[2];
    // Multiple Audio Out: the AIEB1 on the board, its 8 outputs (AS1..AS6, DIGITAL L/R) as the fifo has the main pair (8 a frame,
    // always in step with it: zeros without the board), resampled alike
    a4000::Aieb1 aieb1;
    bool aieb1_on = false;
    std::vector<std::pair<int, std::string>> events;  // this block's MIDI IN (sample, bytes)
    std::vector<float> fifo_aux;
    juce::LagrangeInterpolator interp_aux[a4000::Board::kAuxChannels];
    std::vector<int16_t> pcm_aux = std::vector<int16_t>(a4000::Board::kAuxChannels * 4096);
    std::vector<float> scratch;
    double last_pub_s = -1;
    uint64_t eeprom_seen = 0;                          // Board::eeprom_writes at the last capture
    MidiParser midi_out;
    bool a5000 = false;
    juce::File floppy_target;                          // where the floppy in the drive writes back to (this thread's own copy)
    bool floppy_made = false;                          // a floppy made from a zip: written back whatever Settings' write-back says
    // the editor (Processor::ed_*)
    bool ed_mode = false;
    int ed_protect_saved = -1;
    std::vector<std::string> ed_keys;                  // the key script, run in machine time
    size_t ed_key_pos = 0;
    uint64_t ed_key_at = 0;
    bool ed_keys_on = false;
    struct KeyUp { uint64_t at; int row, bit; };
    std::vector<KeyUp> ed_key_up;
    int ed_step_tries = 0;
    uint64_t ed_step_since = 0;
    double ed_last_box = -1, ed_box_seen = -1, ed_box_pushed = -1;   // the bulk box: last look, since when it shows, when knob 5 went
    std::vector<int16_t> pcm = std::vector<int16_t>(2 * 4096);
    std::vector<float> ch;                             // one channel of the fifo for the resampler
};

const char* const Processor::kAuxBusNames[kAuxBuses] = {"AS1-AS2", "AS3-AS4", "AS5-AS6", "Digital Out", "AsgnOut L&R"};

juce::AudioProcessor::BusesProperties Processor::make_buses()
{
    // the A/D converter: off until the host routes something in (the instrument), on (the effect, A-Series FX: its main input)
    auto b = BusesProperties().withInput("Audio In", juce::AudioChannelSet::stereo(), !JucePlugin_IsSynth)
                 .withOutput("Output", juce::AudioChannelSet::stereo(), true);
    for (const char* n : kAuxBusNames) b = b.withOutput(n, juce::AudioChannelSet::stereo(), false);   // (off until the host turns them on)
    return b;
}

Processor::Processor()
    : AudioProcessor(make_buses())
{
    load_settings();
    multi_out = settings().multi_out;                  // (a project may say otherwise: setStateInformation)
    keeper_ = std::thread([this] { keeper_main(); });
    start_boot();
}

Processor::~Processor()
{
    alive_->store(false, std::memory_order_release);
    keeper_quit_ = true;
    if (keeper_.joinable()) keeper_.join();
    folder_writeback_now();
    stop_engine();
    { std::lock_guard<std::mutex> l(media_m_); media_.internal.reset(); }
    release_internal();
}

// The settings file's options: Windows %APPDATA%\A-Series\A-Series.settings, macOS ~/Library/Application Support/A-Series/,
// Linux ~/A-Series/ (JUCE's PropertiesFile places it); the EEPROMs and INTERNAL go beside it (settings_dir)
static juce::PropertiesFile::Options settings_options()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "A-Series";
    o.filenameSuffix = "settings";
    o.folderName = "A-Series";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}

// the settings file's folder; before m40 (when the project was A5005) the A5005 folder beside it: copied over once
juce::File Processor::settings_dir()
{
    if (const char* env = std::getenv("ASERIES_SETTINGS_DIR"); env && *env)
        return juce::File(juce::String::fromUTF8(env));
    const juce::File dir = settings_options().getDefaultFile().getParentDirectory(), old = dir.getSiblingFile("A5005");
    if (!dir.isDirectory() && old.isDirectory() && old.copyDirectoryTo(dir)) {
        const juce::File was = dir.getChildFile("A5005.settings");
        if (was.existsAsFile()) was.moveFileTo(dir.getChildFile("A-Series.settings"));
    }
    return dir;
}

void Processor::load_settings()
{
    const juce::File sf = settings_dir().getChildFile("A-Series.settings");   // (moved over from A5005 the first time)
    juce::PropertiesFile pf(sf, settings_options());
    Settings s;
    s.fw_folder = pf.getValue("fw_folder");
    s.library = pf.getValue("library");
    if (s.library.isEmpty())                           // (before m47: the three folders of the FLOPPY, DRIVE / CD and FOLDER views)
        for (const char* k : {"browse_folder", "image_folder", "floppy_folder"})
            if (s.library.isEmpty()) s.library = pf.getValue(k);
    s.scsi_folder = pf.getValue("scsi_folder");
    s.scsi_id = pf.getIntValue("scsi_id", 2);
    if (s.scsi_id != 2 && s.scsi_id != 3 && s.scsi_id != 5 && s.scsi_id != 6) s.scsi_id = 2;   // (0, 1 and 4 are the image's, INTERNAL's, the CD's)
    s.scsi_mb = juce::jlimit(0, 2047, pf.getIntValue("scsi_mb", 0));
    s.a5000 = pf.getBoolValue("a5000", true);
    s.simm = pf.getIntValue("simm", 128);
    s.writeback = pf.getBoolValue("writeback", true);
    s.turbo_boot = pf.getBoolValue("turbo_boot", true);
    s.fast_load = pf.getBoolValue("fast_load", true);
    s.multi_out = pf.getBoolValue("multi_out", false);
    s.dac_model = pf.getBoolValue("dac_model", true);
    s.enc_midi = pf.getValue("enc_midi");
    enc_midi.load(s.enc_midi.toStdString());
    // the LCD and the framebuffer's look the user chose last: what a new instance starts with (a project's own look overrides it, setStateInformation)
    set_look(false, {pf.getIntValue("lcd_contrast", 50), pf.getIntValue("lcd_hue", 0), pf.getBoolValue("lcd_inv", false)});
    set_look(true, {pf.getIntValue("fb_contrast", 50), pf.getIntValue("fb_hue", 100), pf.getBoolValue("fb_inv", true)});
    s.floppy_lib = juce::StringArray::fromLines(pf.getValue("floppy_library"));
    s.floppy_lib.removeEmptyStrings();
    dac_model_ = s.dac_model;
    std::lock_guard<std::mutex> l(settings_m_);
    settings_ = s;
}

// the look as the settings page last set it, into the settings file (every new instance starts from it; a saved project keeps its own)
void Processor::remember_look()
{
    juce::PropertiesFile pf(settings_dir().getChildFile("A-Series.settings"), settings_options());
    pf.setValue("lcd_contrast", lcd_contrast.load());
    pf.setValue("lcd_hue", lcd_hue.load());
    pf.setValue("lcd_inv", lcd_inv.load());
    pf.setValue("fb_contrast", fb_contrast.load());
    pf.setValue("fb_hue", fb_hue.load());
    pf.setValue("fb_inv", fb_inv.load());
    pf.saveIfNeeded();
}

void Processor::save_settings()
{
    juce::PropertiesFile pf(settings_dir().getChildFile("A-Series.settings"), settings_options());
    const Settings s = settings();
    pf.setValue("fw_folder", s.fw_folder);
    pf.setValue("library", s.library);
    pf.setValue("scsi_folder", s.scsi_folder);
    pf.setValue("scsi_id", s.scsi_id);
    pf.setValue("scsi_mb", s.scsi_mb);
    pf.setValue("a5000", s.a5000);
    pf.setValue("simm", s.simm);
    pf.setValue("writeback", s.writeback);
    pf.setValue("turbo_boot", s.turbo_boot);
    pf.setValue("fast_load", s.fast_load);
    pf.setValue("multi_out", s.multi_out);
    pf.setValue("dac_model", s.dac_model);
    pf.setValue("enc_midi", s.enc_midi);
    pf.setValue("floppy_library", s.floppy_lib.joinIntoString("\n"));
    pf.saveIfNeeded();
}

void Processor::flush_enc_midi()
{
    if (!enc_midi.take_dirty()) return;
    { std::lock_guard<std::mutex> l(settings_m_); settings_.enc_midi = juce::String(enc_midi.save()); }
    save_settings();
}

Settings Processor::settings() const
{
    std::lock_guard<std::mutex> l(settings_m_);
    return settings_;
}

void Processor::set_settings(const Settings& s, bool reboot)
{
    Settings old;
    {
        std::lock_guard<std::mutex> l(settings_m_);
        old = settings_;
        settings_ = s;
        settings_.enc_midi = juce::String(enc_midi.save());   // (the learn is not the dialog's)
    }
    dac_model_ = s.dac_model;                          // (the audio thread switches at its next block)
    save_settings();
    // the folder drive: (re)built when its folder or id changes
    if (s.scsi_folder != old.scsi_folder || s.scsi_id != old.scsi_id || s.scsi_mb != old.scsi_mb || !media_.folder != s.scsi_folder.isEmpty()) {
        folder_writeback_now();
        std::shared_ptr<FolderDrive> d;
        std::string msg;
        if (s.scsi_folder.isNotEmpty()) {
            d = make_folder_drive(utf8(s.scsi_folder), msg, unsigned(s.scsi_mb));
            note(d ? "folder " + s.scsi_folder + " on SCSI id " + juce::String(s.scsi_id) + ": " + juce::String(msg) : juce::String(msg));
        }
        int old_id;
        {
            std::lock_guard<std::mutex> l(media_m_);
            old_id = media_.folder_id;
            media_.folder = d;
            media_.folder_id = d ? s.scsi_id : -1;
        }
        const int id = s.scsi_id;
        queue([this, d, id, old_id](Engine& e) {
            if (old_id >= 0) e.board->detach_scsi(old_id);
            if (d) {
                e.board->detach_scsi(id);
                e.board->attach_scsi_host(id, d->img.data.size(), [d](uint64_t o, uint8_t* dst, size_t n) {
                    std::lock_guard<std::mutex> l(d->m);
                    const size_t have = o < d->img.data.size() ? size_t(std::min<uint64_t>(n, d->img.data.size() - o)) : 0;
                    if (have) std::memcpy(dst, d->img.data.data() + o, have);
                    if (have < n) std::memset(dst + have, 0, n - have);
                }, false, [d](uint64_t o, const uint8_t* src, size_t n) {
                    std::lock_guard<std::mutex> l(d->m);
                    if (o >= d->img.data.size()) return;
                    std::memcpy(d->img.data.data() + o, src, size_t(std::min<uint64_t>(n, d->img.data.size() - o)));
                    d->dirty = true;
                    d->last_write = std::chrono::steady_clock::now();
                });
            }
        });
    }
    if (reboot) start_boot();
}

void Processor::restart() { start_boot(); }

juce::String Processor::status_text() const
{
    std::lock_guard<std::mutex> l(status_m_);
    return status_msg_;
}

void Processor::note(const juce::String& s)
{
    std::lock_guard<std::mutex> l(status_m_);
    note_ = s;
}

juce::String Processor::last_note() const
{
    std::lock_guard<std::mutex> l(status_m_);
    return note_;
}

// ---------------------------------------------------------------------------------------------------- the machine

void Processor::stop_engine()
{
    boot_abort_ = true;
    if (boot_.joinable()) boot_.join();
    boot_abort_ = false;
    std::unique_ptr<Engine> old;
    {
        std::lock_guard<std::mutex> l(eng_m_);
        old = std::move(eng_);
    }
    if (old && old->board) {
        floppy_back(*old, true, true);
        capture_eeprom(*old, true);
    }
    flush_eeprom(true);
}

void Processor::start_boot()
{
    stop_engine();
    const uint64_t gen = ++gen_;
    {
        std::lock_guard<std::mutex> l(out_m_);
        std::fill(out_.lcd.begin(), out_.lcd.end(), 0);
        out_.leds = 0;
        out_.lcd_seq++;
    }
    {
        std::lock_guard<std::mutex> l(media_m_);   // the folder drive is built here the first time
        if (!media_.folder && settings().scsi_folder.isNotEmpty()) {
            std::string msg;
            media_.folder = make_folder_drive(utf8(settings().scsi_folder), msg, unsigned(settings().scsi_mb));
            media_.folder_id = media_.folder ? settings().scsi_id : -1;
        }
    }
    status_ = Status::Booting;
    boot_ = std::thread([this, s = settings(), gen] { boot_main(s, gen); });
}

void Processor::attach_media(Engine& e)
{
    std::lock_guard<std::mutex> l(media_m_);
    if (!media_.floppy.empty()) {
        e.board->insert_disk(media_.floppy);
        e.floppy_target = media_.floppy_file;
        e.floppy_made = media_.floppy_from != juce::File();
    }
    auto hd_attach = [&](int id, std::shared_ptr<ImageFile> f) {
        e.board->attach_scsi_host(id, f->size, [f](uint64_t o, uint8_t* d, size_t n) { f->read(o, d, n); }, false,
                                  [f](uint64_t o, const uint8_t* q, size_t n) { f->write(o, q, n); });
    };
    if (media_.hd) hd_attach(kHdId, media_.hd);
    if (media_.internal) hd_attach(kInternalId, media_.internal);
    if (media_.cd) e.board->attach_scsi_cd(kCdId, media_.cd);
    if (auto d = media_.folder) {
        e.board->attach_scsi_host(media_.folder_id, d->img.data.size(), [d](uint64_t o, uint8_t* dst, size_t n) {
            std::lock_guard<std::mutex> l2(d->m);
            const size_t have = o < d->img.data.size() ? size_t(std::min<uint64_t>(n, d->img.data.size() - o)) : 0;
            if (have) std::memcpy(dst, d->img.data.data() + o, have);
            if (have < n) std::memset(dst + have, 0, n - have);
        }, false, [d](uint64_t o, const uint8_t* src, size_t n) {
            std::lock_guard<std::mutex> l2(d->m);
            if (o >= d->img.data.size()) return;
            std::memcpy(d->img.data.data() + o, src, size_t(std::min<uint64_t>(n, d->img.data.size() - o)));
            d->dirty = true;
            d->last_write = std::chrono::steady_clock::now();
        });
    }
}

void Processor::boot_main(Settings s, uint64_t gen)
{
    const bool log = std::getenv("ASERIES_LOG") != nullptr;   // the boot's steps on stderr (tests/vst3_host.cpp)
    auto fail = [&](Status st, const juce::String& msg) {
        if (log) std::fprintf(stderr, "A-Series: %s\n", msg.toRawUTF8());
        { std::lock_guard<std::mutex> l(status_m_); status_msg_ = msg; }
        status_ = st;
    };
    // the firmware: the master's 0475mst1.pgm ("A4000/5000") and the slave's 0475slv1.pgm ("A5000"), or decoded images
    juce::File dir(s.fw_folder);
    if (s.fw_folder.isEmpty() || !dir.isDirectory()) { fail(Status::NeedFirmware, "Choose the firmware folder: SETTINGS"); return; }
    std::vector<uint8_t> master, slave;
    uint32_t mload = 0x40000, sload = 0x40000;
    for (const auto& f : dir.findChildFiles(juce::File::findFiles, false, "*")) {
        const juce::String x = f.getFileExtension().toLowerCase();
        if ((x != ".pgm" && x != ".bin") || f.getSize() > 16 * 1024 * 1024 || f.getSize() < 0x400) continue;
        std::vector<uint8_t> file;
        if (!read_file(path_of(f), file)) continue;
        std::vector<uint8_t> image;
        uint32_t load = 0x40000;
        std::string err;
        bool is_slave = false;
        if (std::memcmp(file.data(), "A4000/5000", 10) == 0) { if (!a4000::decode_pgm(file, image, load, err)) continue; }
        else if (std::memcmp(file.data(), "A5000", 5) == 0) { if (!a4000::decode_pgm(file, image, load, err)) continue; is_slave = true; }
        else if (x == ".bin") {
            image = file;
            static const char banner[] = "A5000 Slave V";
            is_slave = std::search(image.begin(), image.end(), banner, banner + sizeof banner - 1) != image.end();
            static const char ms[] = "A4000";
            if (!is_slave && std::search(image.begin(), image.end(), ms, ms + 5) == image.end()) continue;
        } else continue;
        if (is_slave) { if (slave.empty()) { slave = std::move(image); sload = load; } }
        else if (master.empty()) { master = std::move(image); mload = load; }
    }
    if (master.empty()) { fail(Status::NeedFirmware, "No 0475mst1.pgm in " + s.fw_folder + ": SETTINGS"); return; }

    auto e = std::make_unique<Engine>();
    a4000::Options o;
    o.console_to_stdout = false;
    o.a5000 = s.a5000 && !slave.empty();
    settings_dir().createDirectory();
    o.eeprom_path = settings_dir().getChildFile(o.a5000 ? "a5000_settings.eep" : "a4000_settings.eep").getFullPathName().toStdString();
    o.sample_ram_mb = unsigned(s.simm);
    o.fast_floppy = true;
    e->a5000 = o.a5000;
    e->board = std::make_unique<a4000::Board>(o);
    if (!e->board->load_app(master, mload)) { fail(Status::Failed, "The firmware image does not fit the flash"); return; }
    if (o.a5000 && !e->board->load_slave(slave, sload)) { fail(Status::Failed, "The slave firmware does not fit its flash"); return; }
    e->board->reset();
    open_internal();                                   // (the first boot makes INTERNAL: in this thread, not the host's)
    attach_media(*e);
    if (s.a5000 && !o.a5000) note("A5000: 0475slv1.pgm is missing from the firmware folder: running as an A4000");
    { std::lock_guard<std::mutex> l(status_m_); status_msg_ = "Booting"; }

    // the boot as fast as it goes (12 s of machine time), the panel shown as it comes up
    if (s.turbo_boot) {
        auto last = now_ms();
        while (e->machine_s < 12.0 && !boot_abort_ && gen == gen_) {
            run_slice(*e, 0.006, nullptr, nullptr);
            if (now_ms() - last > 33) { last = now_ms(); publish(*e, true); }
        }
    }
    if (boot_abort_ || gen != gen_) return;
    capture_eeprom(*e, false);
    while (e->board->audio_take(e->pcm.data(), 4096)) {}   // the boot's sound is not played
    {
        std::lock_guard<std::mutex> l(eng_m_);
        eng_ = std::move(e);
    }
    { std::lock_guard<std::mutex> l(status_m_); status_msg_.clear(); }
    a5000_ = o.a5000;
    if (log) std::fprintf(stderr, "A-Series: running (%s, %d MB samples)\n", o.a5000 ? "A5000" : "A4000", s.simm);
    status_ = Status::Running;
}

void Processor::queue(Command c)
{
    std::lock_guard<std::mutex> l(commands_m_);
    commands_.push_back(std::move(c));
}

void Processor::push(const PanelEvent& ev)
{
    std::lock_guard<std::mutex> l(events_m_);
    events_.push_back(ev);
}

std::vector<PanelEvent> Processor::take_events()
{
    std::vector<PanelEvent> evs;
    std::lock_guard<std::mutex> l(events_m_);
    evs.swap(events_);
    return evs;
}

void Processor::pull(PanelOut& out, uint32_t have_seq) const
{
    std::lock_guard<std::mutex> l(out_m_);
    if (out_.lcd_seq != have_seq) { out.lcd = out_.lcd; out.lcd_seq = out_.lcd_seq; }
    out.leds = out_.leds;
    out.floppy_busy = out_.floppy_busy;
}

void Processor::apply_inputs(Engine& e)
{
    std::vector<Command> cmds;
    { std::lock_guard<std::mutex> l(commands_m_); cmds.swap(commands_); }
    for (auto& c : cmds) c(e);
    for (const auto& ev : take_events()) {
        int row, bit;
        if (ev.kind == PanelEvent::Key) { key_pos(ev.a, row, bit); e.board->set_key(row, bit, ev.b != 0); }
        else if (ev.kind == PanelEvent::Enc && ev.a >= 0 && ev.a < 5) e.enc_q[ev.a] += ev.b;
        else if (ev.kind == PanelEvent::KnobPush && ev.a >= 0 && ev.a < 5) {
            key_pos(14 + ev.a, row, bit);
            e.board->set_key(row, bit, true);
            e.knob_release[ev.a] = e.board->cycles() + uint64_t(kCpuHz * 0.15);
        }
    }
}

void Processor::run_slice(Engine& e, double seconds, std::vector<float>* audio, juce::MidiBuffer* midi_out)
{
    // encoder steps 6 ms apart, knob pushes let go after 150 ms
    if (e.machine_s >= e.enc_next)
        for (int i = 0; i < 5; i++)
            if (e.enc_q[i]) { const int d = e.enc_q[i] > 0 ? 1 : -1; e.board->encoder(i, d); e.enc_q[i] -= d; e.enc_next = e.machine_s + 0.006; }
    for (int i = 0; i < 5; i++)
        if (e.knob_release[i] && e.board->cycles() >= e.knob_release[i]) { int r, b; key_pos(14 + i, r, b); e.board->set_key(r, b, false); e.knob_release[i] = 0; }
    e.board->run_cycles(uint64_t(seconds * kCpuHz));
    e.machine_s += seconds;
    const std::string mo = e.board->take_midi_out();
    if (e.ed_mode) {                                   // the editor's replies: to the editor only
        if (!mo.empty()) { std::lock_guard<std::mutex> l(ed_m_); ed_in_.insert(ed_in_.end(), mo.begin(), mo.end()); }
    } else if (midi_out)
        for (char c : mo) e.midi_out.feed(uint8_t(c), [&](const uint8_t* d, int n) { midi_out->addEvent(d, n, 0); });
    ed_tick(e);
    if (const uint64_t d = e.board->disk_bytes(); d != e.disk_seen) {
        if (e.machine_s - e.disk_last > 0.3) e.disk_burst = 0;
        e.disk_burst += d - e.disk_seen;
        e.disk_seen = d;
        e.disk_last = e.machine_s;
        if (e.disk_burst >= 16384) e.disk_until = e.machine_s + 0.3;   // (a load: not a few sectors now and then)
    }
    while (size_t n = e.board->audio_take(e.pcm.data(), 4096, e.pcm_aux.data())) {
        if (!audio) continue;
        for (size_t i = 0; i < 2 * n; i++) audio->push_back(e.pcm[i] / 32768.0f);
        if (audio == &e.fifo)                          // (the board's outputs with the same frames; zeros without it)
            for (size_t i = 0; i < a4000::Board::kAuxChannels * n; i++) e.fifo_aux.push_back(e.pcm_aux[i] / 32768.0f);
    }
}

void Processor::publish(Engine& e, bool force)
{
    if (!force && e.machine_s - e.last_pub_s < 0.03) return;
    e.last_pub_s = e.machine_s;
    const auto f = e.board->lcd_frame();
    std::vector<uint8_t> lcd(320 * 80, 0);
    const int w = std::min(f.width, 320), h = std::min(f.height, 80);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) lcd[size_t(y * 320 + x)] = f.at(x, y) ? 1 : 0;
    scsi_own_ = e.board->scsi_own_id();
    const uint32_t leds = ~uint32_t(e.board->latch(0xB)) & 0x3FFFu;
    const bool busy = (e.board->fdc_control() & 0x30) == 0x20;
    std::lock_guard<std::mutex> l(out_m_);
    if (lcd != out_.lcd) { out_.lcd.swap(lcd); out_.lcd_seq++; }
    out_.leds = leds;
    out_.floppy_busy = busy;
}

void Processor::floppy_back(Engine& e, bool force, bool sync)
{
    const juce::File file = e.floppy_target;
    if (file == juce::File() || !e.board->disk_dirty() || !(settings().writeback || e.floppy_made)) return;
    if (!force && e.board->fdc_control() & 0x30) return;      // still busy
    std::vector<uint8_t> data = e.board->disk_image();
    e.board->disk_clean();
    if (sync) {
        if (write_file(path_of(file), data)) note(file.getFileName() + ": written back");
        else note("cannot write " + file.getFullPathName());
        std::lock_guard<std::mutex> l(media_m_);
        if (media_.floppy_file == file) media_.floppy = std::move(data);
        return;
    }
    auto alive = alive_;
    juce::MessageManager::callAsync([this, alive = std::move(alive), file, data = std::move(data)] {
        const bool ok = write_file(path_of(file), data);
        if (!alive->load(std::memory_order_acquire)) return;
        if (ok) note(file.getFileName() + ": written back");
        else note("cannot write " + file.getFullPathName());
        std::lock_guard<std::mutex> l(media_m_);
        if (media_.floppy_file == file) media_.floppy = data;
    });
}

void Processor::capture_eeprom(Engine& e, bool force)
{
    static_assert(EepromSync::kMaxBytes == a4000::Board::kEepromSize);
    if (!e.board) return;
    if (!force && e.board->eeprom_busy()) return;      // wait for I2C STOP before capturing on RT/keeper slices
    const uint64_t writes = e.board->eeprom_writes();
    if (writes == e.eeprom_seen) return;
    const auto& data = e.board->eeprom_data();
    if (eeprom_sync_.capture(data.data(), data.size(), e.a5000, now_ms()))
        e.eeprom_seen = writes;
}

void Processor::flush_eeprom(bool force)
{
    juce::String failed_note;
    eeprom_sync_.flush(force, now_ms(), kEepromFlushDelayMs,
        [&](bool is_a5000, const uint8_t* data, size_t size) {
            const juce::File dir = settings_dir();
            dir.createDirectory();
            const juce::File file = dir.getChildFile(is_a5000 ? "a5000_settings.eep" : "a4000_settings.eep");
            if (a4000::write_eeprom_file(utf8(file.getFullPathName()), data, size)) {
                eeprom_write_failed_ = false;
                return true;
            }
            if (!eeprom_write_failed_) {
                eeprom_write_failed_ = true;
                failed_note = "cannot write " + file.getFileName();
            }
            return false;
        });
    if (failed_note.isNotEmpty()) note(failed_note);
}

// ---------------------------------------------------------------------------------------------------- audio

void Processor::prepareToPlay(double sampleRate, int)
{
    host_rate_ = sampleRate > 0 ? sampleRate : 44100;
    dac_.prepare(dacmodel::pcm1716_aseries(), a4000::Board::kSampleRate, host_rate_, kDacChannels);   // (once per rate: ~0.1 s)
}

void Processor::releaseResources() {}

bool Processor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
    for (int b = 1; b < layouts.outputBuses.size(); b++)     // the AIEB1's pairs: stereo, or off
        if (!layouts.outputBuses[b].isDisabled() && layouts.outputBuses[b] != juce::AudioChannelSet::stereo()) return false;
    if (layouts.inputBuses.size() > 1) return false;                // the audio input: off, mono or stereo
    if (layouts.inputBuses.isEmpty()) return true;
    const auto& in = layouts.inputBuses[0];
    return in.isDisabled() || in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void Processor::set_multi_out(bool on)
{
    if (multi_out.load() == on) return;
    multi_out = on;                                    // (the audio thread puts the board in or takes it out before its next block)
    Settings s = settings();
    s.multi_out = on;
    set_settings(s, false);
}

void Processor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
#if JucePlugin_IsSynth
    buffer.clear();
#else
    const int n = buffer.getNumSamples();
    const int nch = buffer.getNumChannels();
    const bool hasIn = getBusCount(true) > 0 && getBus(true, 0)->isEnabled();
    const int ic = hasIn ? getChannelCountOfBus(true, 0) : 0;
    const int oc = getBusCount(false) > 0 ? getChannelCountOfBus(false, 0) : 0;
    if (n <= 0 || nch <= 0 || ic <= 0 || oc <= 0 || ic > nch || oc > nch) {
        buffer.clear();
    } else {
        auto ib = getBusBuffer(buffer, true, 0);
        auto ob = getBusBuffer(buffer, false, 0);
        const float* in0 = ib.getReadPointer(0);
        const float* in1 = ic > 1 ? ib.getReadPointer(1) : in0;
        float* out0 = ob.getWritePointer(0);
        float* out1 = oc > 1 ? ob.getWritePointer(1) : nullptr;
        if (out0 != in0) std::memmove(out0, in0, size_t(n) * sizeof(float));
        if (out1 && out1 != in1) std::memmove(out1, in1, size_t(n) * sizeof(float));
        for (int c = 0; c < nch; ++c) {
            float* ch = buffer.getWritePointer(c);
            if (ch != out0 && ch != out1) buffer.clear(c, 0, n);
        }
    }
#endif
    midi.clear();
    au_last_[0] = au_last_[1] = 0.0f;
    au_hold_until_ = 0;
    au_quiet_ = true;
}

void Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals nd;
    last_block_ms_ = now_ms();
    const int n = buffer.getNumSamples();
    const int nch = buffer.getNumChannels();
    if (n <= 0 || nch <= 0) { buffer.clear(); midi.clear(); return; }
    const int ramp = std::max(1, int(host_rate_ * 0.005));   // 5 ms each way
    // A block with no sound (the machine loading or busy elsewhere): the sound fades out from its last sample instead of stopping
    // at once, and comes back with a fade-in from where it starts again (a click each way otherwise)
    auto silent = [&] {
        au_hold_until_ = now_ms() + 60;               // (and stays quiet a moment: an editor job is often several fast stretches)
        if (!au_quiet_) {
            au_quiet_ = true;
            for (int c = 0; c < nch; c++) {
                float* out = buffer.getWritePointer(c);
                const float v = au_last_[std::min(c, 1)];
                for (int i = 0; i < std::min(n, ramp); i++) out[i] = v * (0.5f + 0.5f * std::cos(3.14159265f * float(i + 1) / float(ramp)));
            }
            au_last_[0] = au_last_[1] = 0;
        }
    };
    std::unique_lock<std::mutex> lock(eng_m_, std::try_to_lock);
    if (!lock.owns_lock() || !eng_) { buffer.clear(); midi.clear(); silent(); return; }
    Engine& e = *eng_;
    apply_inputs(e);
    // AUDIO IN: the host's input, to the board's A/D converter at 44.1 kHz.  Read before buffer.clear(): input and output share buffer.
    if (getBusCount(true) > 0 && getBus(true, 0)->isEnabled()) {
        const int ic = getChannelCountOfBus(true, 0);
        if (ic > 0 && ic <= nch) {
            auto ib = getBusBuffer(buffer, true, 0);
            if (std::fabs(e.adc.rate() - host_rate_) > 1e-6) e.adc.prepare(host_rate_);
            const float* l = ib.getReadPointer(0);
            const float* r = ic > 1 ? ib.getReadPointer(1) : l;
            e.in_pcm.clear();
            e.adc.process(l, r, n, float(std::min(2.0, 2.0 * rec_vol.load())), e.in_pcm);   // REC VOL: unity at its default, 12 o'clock
            if (!e.in_pcm.empty()) e.board->audio_input(e.in_pcm.data(), e.in_pcm.size() / 2);
        }
    } else if (e.adc.rate() > 0) e.adc.reset();         // (off: starts clean when it is routed again)
    buffer.clear();
    // MIDI IN: the host's events, in order, each at its own sample of the block (below)
    std::vector<std::pair<int, std::string>>& events = e.events;
    events.clear();
    int enc_d[EncMidi::kEnc] = {};
    for (const auto m : midi) {
        const auto msg = m.getMessage();
        // a controller learned by an encoder (or being learned) turns it and does not reach the sampler
        if (msg.isController() && enc_midi.process(msg.getChannel() - 1, msg.getControllerNumber(), msg.getControllerValue(), enc_d)) continue;
        if (msg.isNoteOnOrOff()) note_seen(msg.getNoteNumber(), msg.isNoteOn());
        else if (msg.isAllNotesOff() || msg.isAllSoundOff()) for (auto& w : notes_) w = 0;
        if (msg.isSysEx() || msg.getRawDataSize() > 0)
            events.emplace_back(m.samplePosition, std::string(reinterpret_cast<const char*>(msg.getRawData()), size_t(msg.getRawDataSize())));
    }
    for (int i = 0; i < EncMidi::kEnc; i++) e.enc_q[i] += enc_d[i];
    midi.clear();
    if (fast_now(e)) {                                 // loading: the keeper thread runs the machine ahead; silence meanwhile
        for (const auto& ev : events) e.board->serial_input(ev.second, 0);
        silent();
        return;
    }
    const bool held = au_quiet_ && now_ms() < au_hold_until_;   // (rendered, not heard)
    if (au_quiet_ && !held) { au_quiet_ = false; au_fade_in_ = ramp; au_fade_wait_ = true; }
    if (multi_out.load() != e.aieb1_on) {             // Multiple Audio Out turned on or off: the board in or out
        e.aieb1_on = multi_out.load();
        e.board->set_aieb1(e.aieb1_on ? &e.aieb1 : nullptr);
        e.board->set_aux_out(e.aieb1_on);             // (off: ASSIGNABLE OUT L/R is mixed into the main pair)
    }
    // Run the machine until the resampler has what this block needs, and no further (what is rendered ahead is heard that much
    // later); each MIDI event goes in when the machine has rendered up to the event's sample, so a note sounds the sampler's own
    // time after its place in the block, wherever that is (and not all at the block's start, up to a block early or late).
    const double ratio = double(a4000::Board::kSampleRate) / host_rate_;
    auto render_to = [&](int frames) {
        while (int(e.fifo.size() / 2) < frames) {
            const int missing = frames - int(e.fifo.size() / 2);
            run_slice(e, std::min(kSlice, double(missing + 1) / a4000::Board::kSampleRate), &e.fifo, &midi);
        }
    };
    for (const auto& ev : events) {
        render_to(int(std::clamp(ev.first, 0, n) * ratio));
        e.board->serial_input(ev.second, 0);
    }
    const int need = int(std::ceil(n * ratio)) + 4;
    render_to(need);
    publish(e, false);
    floppy_back(e, false);
    capture_eeprom(e, false);
    // 44.1 kHz -> the host's rate: the output DAC model (DacModel.h, Settings::dac_model) or the plain 4-point resampler
    const double v = master_vol.load();
    const float gain = float(std::min(1.0, 2 * v * v));
    const int avail = int(e.fifo.size() / 2);
    std::vector<float>& ch = e.ch;
    if (ch.size() < size_t(avail)) ch.resize(size_t(avail) * 2);
    constexpr int na = a4000::Board::kAuxChannels;
    if (int(e.fifo_aux.size()) < avail * na) e.fifo_aux.resize(size_t(avail) * na, 0.0f);
    if (e.scratch.size() < size_t(n)) e.scratch.resize(size_t(n));
    // Multiple Audio Out: the AIEB1's pairs on buses 1-4 and ASSIGNABLE OUT L/R on bus 5 (when the host has them on), resampled as
    // the main pair; a pair the host has off is computed for nothing (or into a scratch buffer), so its resampler stays in step.
    // MASTER VOLUME does not act on them (as on the unit).
    auto aux_dst = [&](int c) -> float* {
        const int bus = 1 + c / 2;
        if (bus < getBusCount(false) && getBus(false, bus)->isEnabled()) {
            auto ab = getBusBuffer(buffer, false, bus);
            if (c % 2 < ab.getNumChannels()) return ab.getWritePointer(c % 2);
        }
        return nullptr;
    };
    const bool dac = dac_model_.load();
    e.board->set_output_mutes(dac);
    int used = 0;
    if (dac) {
        if (!dac_.ready() || std::fabs(dac_.ratio() - ratio) > 1e-9)   // (a host that never called prepareToPlay with this rate)
            dac_.prepare(dacmodel::pcm1716_aseries(), a4000::Board::kSampleRate, host_rate_, kDacChannels);
        if (!dac_was_on_ || dac_eng_ != &e) { dac_.reset(); dac_eng_ = &e; }
        if (dac_in_.size() < size_t(avail) * kDacChannels) dac_in_.resize(size_t(avail) * kDacChannels * 2);
        const float* in[kDacChannels];
        float* outp[kDacChannels];
        for (int c = 0; c < kDacChannels; c++) {
            float* d = dac_in_.data() + size_t(c) * size_t(avail);
            if (c < 2) for (int i = 0; i < avail; i++) d[i] = e.fifo[size_t(2 * i + c)];
            else for (int i = 0; i < avail; i++) d[i] = e.fifo_aux[size_t(na * i + c - 2)];
            in[c] = d;
            outp[c] = c < 2 ? (c < nch ? buffer.getWritePointer(c) : nullptr) : aux_dst(c - 2);
        }
        used = dac_.process(in, avail, outp, n);
        for (int c = 0; c < std::min(2, nch); c++) juce::FloatVectorOperations::multiply(buffer.getWritePointer(c), gain, n);
        if (held)
            for (int c = 0; c < na; c++) if (outp[2 + c]) juce::FloatVectorOperations::clear(outp[2 + c], n);
        for (auto& r : e.interp) r.reset();            // (ready for a switch back)
        for (auto& r : e.interp_aux) r.reset();
    } else {
        for (int c = 0; c < 2; c++) {
            for (int i = 0; i < avail; i++) ch[size_t(i)] = e.fifo[size_t(2 * i + c)];
            float* out = buffer.getWritePointer(std::min(c, nch - 1));
            used = e.interp[c].process(ratio, ch.data(), out, n, avail, 0);
            juce::FloatVectorOperations::multiply(out, gain, n);
        }
        for (int c = 0; c < na; c++) {
            float* dst = aux_dst(c);
            for (int i = 0; i < avail; i++) ch[size_t(i)] = e.fifo_aux[size_t(na * i + c)];
            e.interp_aux[c].process(ratio, ch.data(), dst ? dst : e.scratch.data(), n, avail, 0);
            if (dst && held) juce::FloatVectorOperations::clear(dst, n);
        }
    }
    dac_was_on_ = dac;
    e.fifo_aux.erase(e.fifo_aux.begin(), e.fifo_aux.begin() + na * std::min(used, avail));
    if (held) buffer.clear();
    else if (au_fade_in_ > 0) {                        // back in, from where the sound starts again (the first samples are silent)
        float* lo = buffer.getWritePointer(0);
        float* ro = buffer.getWritePointer(std::min(1, nch - 1));
        for (int i = 0; i < n && au_fade_in_ > 0; i++) {
            if (au_fade_wait_) {
                if (std::fabs(lo[i]) < 3e-4f && std::fabs(ro[i]) < 3e-4f) { lo[i] = ro[i] = 0; continue; }
                au_fade_wait_ = false;
            }
            const float g = 0.5f - 0.5f * std::cos(3.14159265f * float(ramp - au_fade_in_) / float(ramp));
            lo[i] *= g;
            if (ro != lo) ro[i] *= g;
            au_fade_in_--;
        }
    }
    for (int c = 0; c < std::min(2, nch); c++) {
        au_last_[c] = buffer.getReadPointer(c)[n - 1];
        const float pk = buffer.getMagnitude(c, 0, n);
        if (pk > peak_[size_t(c)].load()) peak_[size_t(c)] = pk;
        if (pk > 0.0003f) loud_ms_ = now_ms();         // (-70 dB)
    }
    e.fifo.erase(e.fifo.begin(), e.fifo.begin() + 2 * std::min(used, avail));
}

// Fast loading (Settings::fast_load): while a disk moves data (0.3 s of machine time after its last byte) or the editor transfers,
// the machine runs as fast as the host lets it, here, and the sound pauses.  A load is mostly the firmware waiting for its next
// timer tick (the board skips those waits: Options::idle_skip), so it goes many times faster than in real time.
bool Processor::fast_now(Engine& e)
{
    const bool f = settings().fast_load && (e.machine_s < e.disk_until || turbo_req_.load() > 0);
    if (f != loading_.load()) e.board->set_fast(f);   // (the effects DSP rests while the sound is dropped)
    loading_ = f;
    return f;
}

// While the host plays no audio, the machine runs here in real time (the sound is dropped); while it loads, as fast as it can.
void Processor::keeper_main()
{
    auto last_wb = now_ms();
    while (!keeper_quit_) {
        bool fast = false;
        // (the lock only while loading: the audio thread's try_lock must not find it taken, or its block is silent)
        if (loading_.load() || turbo_req_.load() > 0) {
            std::unique_lock<std::mutex> l(eng_m_, std::try_to_lock);
            if (l.owns_lock() && eng_ && fast_now(*eng_)) {
                fast = true;
                const double t0 = now_ms();
                apply_inputs(*eng_);
                while (now_ms() - t0 < 8 && fast_now(*eng_)) run_slice(*eng_, 0.006, nullptr, nullptr);   // (8 ms at a time: the lock is let go)
                publish(*eng_, false);
                floppy_back(*eng_, false);
                capture_eeprom(*eng_, false);
            }
        }
        if (fast) { std::this_thread::yield(); continue; }
        std::this_thread::sleep_for(std::chrono::milliseconds(6));
        if (now_ms() - last_block_ms_.load() > 150) {
            std::unique_lock<std::mutex> l(eng_m_, std::try_to_lock);
            if (l.owns_lock() && eng_) {
                apply_inputs(*eng_);
                run_slice(*eng_, 0.006, nullptr, nullptr);
                fast_now(*eng_);                       // (a load starting while the host plays nothing)
                publish(*eng_, false);
                floppy_back(*eng_, false);
                capture_eeprom(*eng_, false);
            }
        }
        // the folder drive goes back into its folder 3 s after the A4000's last write
        if (now_ms() - last_wb > 500) {
            last_wb = now_ms();
            flush_eeprom(false);
            std::shared_ptr<FolderDrive> d;
            { std::lock_guard<std::mutex> l(media_m_); d = media_.folder; }
            bool due = false;
            if (d) {
                std::lock_guard<std::mutex> l(d->m);
                due = d->dirty && std::chrono::steady_clock::now() - d->last_write > std::chrono::seconds(3);
            }
            if (due) {
                const std::string r = folder_writeback(*d);
                if (!r.empty()) note(juce::String(r));
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------- disks

// ---- the floppy
// (the floppy's file goes with it to the thread running the machine: the old floppy's changes go into the old floppy's file)
juce::String Processor::insert_floppy(const juce::File& f)
{
    std::vector<uint8_t> data;
    if (!read_file(path_of(f), data)) return "cannot read " + f.getFileName();
    const size_t k = data.size() / 1024;
    if (data.size() % 1024 || (k != 1440 && k != 720 && k != 1200 && k != 1232)) return f.getFileName() + ": not a 1440 / 720 KB floppy image";
    {
        std::lock_guard<std::mutex> l(media_m_);
        media_.floppy = data;
        media_.floppy_file = f;
        media_.floppy_from = juce::File();
    }
    queue([this, data, f](Engine& e) {
        floppy_back(e, true);
        e.board->insert_disk(data);                    // (a swap: the old one out, the new one in once the firmware has seen it go)
        e.board->disk_clean();
        e.floppy_target = f;
        e.floppy_made = false;
    });
    return f.getFileName() + ": FLOPPY";
}

juce::String Processor::eject_floppy()
{
    juce::String was;
    {
        std::lock_guard<std::mutex> l(media_m_);
        was = media_.floppy.empty() ? juce::String() : (media_.floppy_from != juce::File() ? media_.floppy_from : media_.floppy_file).getFileName();
        media_.floppy.clear();
        media_.floppy_file = juce::File();
        media_.floppy_from = juce::File();
    }
    queue([this](Engine& e) {
        floppy_back(e, true);
        e.board->eject_disk();
        e.floppy_target = juce::File();
        e.floppy_made = false;
    });
    return was.isEmpty() ? juce::String("the floppy drive is empty") : was + " out";
}

juce::String Processor::add_floppy(const juce::File& f)
{
    const juce::String r = insert_floppy(f);
    if (floppy_file() != f) return r;                  // (not a floppy image)
    Settings s = settings();
    if (!s.floppy_lib.contains(f.getFullPathName())) {
        s.floppy_lib.add(f.getFullPathName());
        set_settings(s, false);
    }
    return r;
}

void Processor::clear_floppy_library()
{
    Settings s = settings();
    s.floppy_lib.clear();
    set_settings(s, false);
}

juce::String Processor::floppy_name() const
{
    std::lock_guard<std::mutex> l(media_m_);
    if (media_.floppy.empty()) return {};
    return (media_.floppy_from != juce::File() ? media_.floppy_from : media_.floppy_file).getFileName();
}

juce::File Processor::floppy_file() const
{
    std::lock_guard<std::mutex> l(media_m_);
    return media_.floppy.empty() ? juce::File() : media_.floppy_file;
}

// ---- SCSI 0 (a hard-disk image) and 4 (a CD-ROM image): what the A4000 writes to a hard disk goes into its file at once
juce::String Processor::mount_hd(const juce::File& f)
{
    auto file = std::make_shared<ImageFile>();
    if (!file->open(path_of(f), true)) return "cannot open " + f.getFileName();
    {
        std::lock_guard<std::mutex> l(media_m_);
        media_.hd = file;
        media_.hd_path = f;
    }
    queue([file](Engine& e) {
        e.board->detach_scsi(kHdId);
        e.board->attach_scsi_host(kHdId, file->size, [file](uint64_t o, uint8_t* d, size_t n) { file->read(o, d, n); }, false,
                                  [file](uint64_t o, const uint8_t* q, size_t n) { file->write(o, q, n); });
    });
    return f.getFileName() + ": HARD DISK, SCSI 0" + (file->writable ? juce::String() : juce::String(" (read-only file: saves are lost)"));
}

juce::String Processor::mount_cd(const juce::File& f)
{
    auto img = std::make_shared<a4000::CdImage>();
    std::string err;
    if (!open_cd(path_of(f), *img, err)) return f.getFileName() + ": " + juce::String(err);
    {
        std::lock_guard<std::mutex> l(media_m_);
        media_.cd = img;
        media_.cd_path = f;
    }
    queue([img](Engine& e) {
        e.board->detach_scsi(kCdId);
        e.board->attach_scsi_cd(kCdId, img);
    });
    return f.getFileName() + ": CD-ROM, SCSI 4";
}

juce::String Processor::unmount(int id)
{
    juce::String was;
    {
        std::lock_guard<std::mutex> l(media_m_);
        if (id == kHdId) { was = media_.hd ? media_.hd_path.getFileName() : juce::String(); media_.hd.reset(); media_.hd_path = juce::File(); }
        else if (id == kCdId) { was = media_.cd ? media_.cd_path.getFileName() : juce::String(); media_.cd.reset(); media_.cd_path = juce::File(); }
        else return {};
    }
    if (was.isEmpty()) return "SCSI " + juce::String(id) + " is empty";
    queue([id](Engine& e) { e.board->detach_scsi(id); });
    return was + " out";
}

juce::String Processor::hd_name() const
{
    std::lock_guard<std::mutex> l(media_m_);
    return media_.hd ? media_.hd_path.getFileName() : juce::String();
}

juce::String Processor::cd_name() const
{
    std::lock_guard<std::mutex> l(media_m_);
    return media_.cd ? media_.cd_path.getFileName() : juce::String();
}

juce::String Processor::folder_name() const
{
    std::lock_guard<std::mutex> l(media_m_);
    return media_.folder ? juce::File(juce::String(juce::CharPointer_UTF8(media_.folder->dir.c_str()))).getFileName() : juce::String();
}

// ---- a library file, by what it is
juce::String Processor::open_file(const juce::File& f)
{
    const fs::path p = path_of(f);
    const FileKind kind = file_kind(f.getFileName().toStdString(), uint64_t(std::max<juce::int64>(0, f.getSize())));
    if (kind == FileKind::Floppy) return insert_floppy(f);
    if (kind == FileKind::Zip) return open_made(f);
    if (kind == FileKind::CdRom || (kind != FileKind::Disk && is_cd_image(p))) return mount_cd(f);
    if (kind == FileKind::Disk) return mount_hd(f);
    return open_made(f);
}

namespace {
// what a zip (or other file) is kept as: NAME.img (a floppy; NAME-floppy.img when NAME.img is something else) or NAME.hds
juce::File made_floppy_file(const juce::File& f)
{
    const juce::File a = f.getSiblingFile(f.getFileNameWithoutExtension() + ".img");
    if (!a.existsAsFile() || file_kind(a.getFileName().toStdString(), uint64_t(a.getSize())) == FileKind::Floppy) return a;
    return f.getSiblingFile(f.getFileNameWithoutExtension() + "-floppy.img");
}
juce::File made_disk_file(const juce::File& f) { return f.getSiblingFile(f.getFileNameWithoutExtension() + ".hds"); }
}  // namespace

juce::String Processor::plan_for(const juce::File& f) const
{
    const FileKind kind = file_kind(f.getFileName().toStdString(), uint64_t(std::max<juce::int64>(0, f.getSize())));
    if (kind == FileKind::Floppy || kind == FileKind::CdRom || kind == FileKind::Disk || (kind != FileKind::Zip && is_cd_image(path_of(f)))) return {};
    const juce::File fi = made_floppy_file(f), hd = made_disk_file(f);
    if (fi.existsAsFile()) return "FLOPPY (" + fi.getFileName() + ")";
    if (hd.existsAsFile()) return "HARD DISK (" + hd.getFileName() + ")";
    Made m;
    std::string err;
    if (!plan_made(path_of(f), m, err)) return juce::String(err);
    return m == Made::Floppy ? "FLOPPY" : "HARD DISK";
}

juce::String Processor::open_made(const juce::File& f)
{
    const juce::String from = f.getFileName();
    // made before: what it was made into, with what the A4000 saved to it
    const juce::File fi = made_floppy_file(f), hd = made_disk_file(f);
    if (fi.existsAsFile()) {
        const juce::String r = insert_floppy(fi);
        if (floppy_file() != fi) return r;
        { std::lock_guard<std::mutex> l(media_m_); media_.floppy_from = f; }
        return from + " -> FLOPPY " + fi.getFileName();
    }
    if (hd.existsAsFile()) { const juce::String r = mount_hd(hd); return r.startsWith("cannot") ? r : from + " -> HARD DISK " + hd.getFileName(); }
    std::vector<uint8_t> image;
    bool floppy = false;
    std::string err, label = "FOLDER";
    if (lower_ext(f.getFileName().toStdString()) == "zip") {
        if (!zip_volume(path_of(f), image, floppy, label, err)) return from + ": " + juce::String(err);
    } else {
        std::vector<uint8_t> data;
        if (!read_file(path_of(f), data)) return "cannot read " + from;
        if (!make_volume({{f.getFileName().toStdString(), std::move(data)}}, label, image, floppy, err)) return from + ": " + juce::String(err);
    }
    if (floppy) {                                      // its changes go to NAME.img (made at the A4000's first write)
        {
            std::lock_guard<std::mutex> l(media_m_);
            media_.floppy = image;
            media_.floppy_file = fi;
            media_.floppy_from = f;
        }
        queue([this, image, fi](Engine& e) {
            floppy_back(e, true);
            e.board->insert_disk(image);
            e.board->disk_clean();
            e.floppy_target = fi;
            e.floppy_made = true;
        });
        return from + " -> FLOPPY (saves: " + fi.getFileName() + ")";
    }
    if (!write_file(path_of(hd), image)) return from + " is too big for a floppy, and " + hd.getFileName() + " cannot be written there";
    const juce::String r = mount_hd(hd);
    return r.startsWith("cannot") ? r : from + " -> HARD DISK " + hd.getFileName() + " (too big for a floppy)";
}

// ---- INTERNAL: SCSI 1, the plug-in's own hard disk (a file in the settings folder), always there and kept
// The n-th instance open at once has INTERNAL n ("INTERNAL.hds", "INTERNAL 2.hds" ...): two never write to one file.
namespace {
std::mutex g_internal_m;                               // INTERNAL n taken in this process (a named lock lets the same process in again)
std::set<int> g_internal_taken;
}  // namespace

// (with g_internal_m held) INTERNAL n for this instance, if no other instance has it
bool Processor::take_internal(int n)
{
    if (n < 1 || n >= 64 || g_internal_taken.count(n)) return false;
    auto lock = std::make_unique<juce::InterProcessLock>("A-Series INTERNAL " + juce::String(n));
    if (!lock->enter(0)) return false;
    if (internal_n_) g_internal_taken.erase(internal_n_);
    g_internal_taken.insert(n);
    internal_n_ = n;
    internal_lock_ = std::move(lock);
    return true;
}

void Processor::release_internal()
{
    std::lock_guard<std::mutex> g(g_internal_m);
    if (internal_n_) g_internal_taken.erase(internal_n_);
    internal_n_ = 0;
    internal_lock_.reset();
}

// a project's INTERNAL: the one it had (so two instances in a project keep theirs), if it is free
void Processor::use_internal(int n)
{
    {
        std::lock_guard<std::mutex> g(g_internal_m);
        if (n == internal_n_ || !take_internal(n)) return;
    }
    open_internal();
    std::shared_ptr<ImageFile> file;
    { std::lock_guard<std::mutex> l(media_m_); file = media_.internal; }
    queue([file](Engine& e) {
        e.board->detach_scsi(kInternalId);
        if (file)
            e.board->attach_scsi_host(kInternalId, file->size, [file](uint64_t o, uint8_t* d, size_t n) { file->read(o, d, n); }, false,
                                      [file](uint64_t o, const uint8_t* q, size_t n) { file->write(o, q, n); });
    });
}

void Processor::open_internal()
{
    std::lock_guard<std::mutex> g(g_internal_m);
    for (int n = 1; n < 64 && internal_n_ == 0; n++) take_internal(n);
    if (internal_n_ == 0) { std::lock_guard<std::mutex> l(media_m_); media_.internal_err = "no INTERNAL disk free"; return; }
    const juce::File f = settings_dir().getChildFile(internal_n_ == 1 ? "INTERNAL.hds" : "INTERNAL " + juce::String(internal_n_) + ".hds");
    {
        std::lock_guard<std::mutex> l(media_m_);
        if (media_.internal && media_.internal_path == f) return;
    }
    std::string err;
    if (!f.existsAsFile()) {
        const unsigned mb = settings().scsi_mb > 0 ? unsigned(settings().scsi_mb) : 256u;
        if (!make_internal(path_of(f), mb, err)) { std::lock_guard<std::mutex> l(media_m_); media_.internal_err = juce::String(err); return; }
    }
    auto file = std::make_shared<ImageFile>();
    if (!file->open(path_of(f), true) || !file->writable) {
        std::lock_guard<std::mutex> l(media_m_);
        media_.internal_err = "cannot open " + f.getFullPathName();
        return;
    }
    std::lock_guard<std::mutex> l(media_m_);
    media_.internal = file;
    media_.internal_path = f;
    media_.internal_err.clear();
}

juce::String Processor::internal_info() const
{
    std::lock_guard<std::mutex> l(media_m_);
    if (!media_.internal) return media_.internal_err.isNotEmpty() ? media_.internal_err : juce::String("INTERNAL: made when the sampler first starts");
    return media_.internal_path.getFileNameWithoutExtension() + "  " + juce::String(int(media_.internal->size >> 20)) + " MB";
}

juce::File Processor::internal_file() const
{
    std::lock_guard<std::mutex> l(media_m_);
    return media_.internal ? media_.internal_path : juce::File();
}

juce::File Processor::backup_dir() const
{
    const juce::File lib(settings().library);
    return settings().library.isNotEmpty() && lib.isDirectory() ? lib : settings_dir();
}

juce::String Processor::backup_internal()
{
    std::shared_ptr<ImageFile> file;
    juce::File path;
    {
        std::lock_guard<std::mutex> l(media_m_);
        file = media_.internal;
        path = media_.internal_path;
    }
    if (!file) return "no INTERNAL disk to back up";
    const juce::File dest = backup_dir().getNonexistentChildFile(
        path.getFileNameWithoutExtension() + juce::Time::getCurrentTime().formatted(" %Y-%m-%d %H%M"), ".hds", false);
    std::string err;
    if (!file->copy_to(path_of(dest), err)) return "backup: " + juce::String(err);
    return "backed up: " + dest.getFileName();
}

juce::String Processor::new_internal()
{
    const juce::String b = backup_internal();
    if (!b.startsWith("backed up")) return b;
    juce::File path;
    {
        std::lock_guard<std::mutex> l(media_m_);
        path = media_.internal_path;
        media_.internal.reset();
    }
    auto off = std::make_shared<std::promise<void>>();
    auto done = off->get_future();
    queue([off](Engine& e) { e.board->detach_scsi(kInternalId); off->set_value(); });   // (lets go of the file)
    if (running()) done.wait_for(std::chrono::seconds(2));
    std::string err;
    const juce::File tmp = path.getSiblingFile(path.getFileName() + ".old");
    if (!path.moveFileTo(tmp)) { open_internal(); return b + "; but INTERNAL is still in use: try again"; }
    const unsigned mb = settings().scsi_mb > 0 ? unsigned(settings().scsi_mb) : 256u;
    if (!make_internal(path_of(path), mb, err)) { tmp.moveFileTo(path); open_internal(); return "a new INTERNAL: " + juce::String(err); }
    tmp.deleteFile();
    open_internal();
    std::shared_ptr<ImageFile> file;
    { std::lock_guard<std::mutex> l(media_m_); file = media_.internal; }
    if (file)
        queue([file](Engine& e) {
            e.board->attach_scsi_host(kInternalId, file->size, [file](uint64_t o, uint8_t* d, size_t n) { file->read(o, d, n); }, false,
                                      [file](uint64_t o, const uint8_t* q, size_t n) { file->write(o, q, n); });
        });
    return b + "; a new, empty INTERNAL (" + juce::String(int(mb > 1024 ? 1024 : mb)) + " MB): on the A4000, DISK, F5, id 1, MOUNT off and on";
}

juce::String Processor::folder_writeback_now()
{
    std::shared_ptr<FolderDrive> d;
    { std::lock_guard<std::mutex> l(media_m_); d = media_.folder; }
    if (!d) return "no folder drive";
    bool dirty;
    { std::lock_guard<std::mutex> l(d->m); dirty = d->dirty; }
    if (!dirty) return "nothing new to write back";
    const std::string r = folder_writeback(*d);
    return r.empty() ? juce::String("nothing new to write back") : juce::String(r);
}

// ---------------------------------------------------------------------------------------------------- project state

void Processor::getStateInformation(juce::MemoryBlock& dest)
{
    flush_enc_midi();
    flush_eeprom(true);
    juce::ValueTree t("ASeries");
    t.setProperty("master", master_vol.load(), nullptr);
    t.setProperty("rec", rec_vol.load(), nullptr);
    t.setProperty("width", editor_width.load(), nullptr);
    t.setProperty("editor", editor_on.load(), nullptr);
    t.setProperty("ed_x", ed_x.load(), nullptr);
    t.setProperty("ed_y", ed_y.load(), nullptr);
    t.setProperty("ed_w", ed_w.load(), nullptr);
    t.setProperty("ed_h", ed_h.load(), nullptr);
    t.setProperty("ed_size", ed_size.load(), nullptr);
    t.setProperty("ed_split", ed_split.load(), nullptr);
    t.setProperty("set_size", set_size.load(), nullptr);
    t.setProperty("lcd_contrast", lcd_contrast.load(), nullptr);
    t.setProperty("lcd_hue", lcd_hue.load(), nullptr);
    t.setProperty("lcd_inv", lcd_inv.load(), nullptr);
    t.setProperty("fb_contrast", fb_contrast.load(), nullptr);
    t.setProperty("fb_hue", fb_hue.load(), nullptr);
    t.setProperty("fb_inv", fb_inv.load(), nullptr);
    t.setProperty("multi_out", multi_out.load(), nullptr);
    {
        std::lock_guard<std::mutex> l(media_m_);
        // the floppy (the zip it was made from, if it was), the hard-disk and CD images
        t.setProperty("floppy", media_.floppy.empty() ? juce::String() : (media_.floppy_from != juce::File() ? media_.floppy_from : media_.floppy_file).getFullPathName(), nullptr);
        t.setProperty("drive", media_.hd ? media_.hd_path.getFullPathName() : juce::String(), nullptr);
        t.setProperty("cd", media_.cd ? media_.cd_path.getFullPathName() : juce::String(), nullptr);
        t.setProperty("internal", internal_n_, nullptr);
    }
    juce::MemoryOutputStream out(dest, false);
    t.writeToStream(out);
}

void Processor::setStateInformation(const void* data, int size)
{
    const auto t = juce::ValueTree::readFromData(data, size_t(size));
    if (!t.isValid() || !(t.hasType("ASeries") || t.hasType("A5005"))) return;   // (A5005: projects saved before m40)
    master_vol = double(t.getProperty("master", 0.7));
    rec_vol = double(t.getProperty("rec", 0.5));
    editor_width = int(t.getProperty("width", 0));
    editor_on = bool(t.getProperty("editor", false));
    ed_x = int(t.getProperty("ed_x", -1));
    ed_y = int(t.getProperty("ed_y", -1));
    ed_w = int(t.getProperty("ed_w", 1280));
    ed_h = int(t.getProperty("ed_h", 820));
    ed_split = int(t.getProperty("ed_split", 46));
    ed_size = int(t.getProperty("ed_size", 100));
    set_size = int(t.getProperty("set_size", 0));
    set_look(false, {int(t.getProperty("lcd_contrast", 50)), int(t.getProperty("lcd_hue", 0)), bool(t.getProperty("lcd_inv", false))});
    set_look(true, {int(t.getProperty("fb_contrast", 50)), int(t.getProperty("fb_hue", 100)), bool(t.getProperty("fb_inv", true))});
    multi_out = bool(t.getProperty("multi_out", false));
    const juce::File fl(t.getProperty("floppy").toString()), dr(t.getProperty("drive").toString()), cd(t.getProperty("cd").toString());
    if (t.getProperty("floppy").toString().isNotEmpty() && fl.existsAsFile()) open_file(fl);
    if (t.getProperty("drive").toString().isNotEmpty() && dr.existsAsFile()) open_file(dr);   // (before m47 a CD image too)
    if (t.getProperty("cd").toString().isNotEmpty() && cd.existsAsFile()) mount_cd(cd);
    if (int(t.getProperty("internal", 0)) > 0) use_internal(int(t.getProperty("internal")));
}

// ---------------------------------------------------------------------------------------------------- the editor's link

namespace {
// a panel key by the name build/aseries's key scripts use
bool key_named(const std::string& n, int& row, int& bit)
{
    static const char* const names[] = {"F1", "F2", "F3", "F4", "F5", "F6", "COMMAND", "ASSIGNABLE", "AUDITION", "PLAY", "EDIT", "REC", "DISK",
                                        "UTILITY", "KNOB1", "KNOB2", "KNOB3", "KNOB4", "KNOB5"};
    for (int c = 0; c < 19; c++)
        if (n == names[c]) { key_pos(c, row, bit); return true; }
    return false;
}
// the Bulk Protect switch of firmware V2 (0475mst1): the byte at 0x15F7236, which the code at 0x87C70 / 0x8A1E0 addresses
uint32_t protect_addr(a4000::Board& b)
{
    return b.read32(0x87CA4) == 0x015F7236u && b.read32(0x8A21C) == 0x015F7236u ? 0x15F7236u : 0;
}
// LCD rows (bits as hex, MSB = leftmost pixel) at (x0, y0), w wide
bool lcd_rows(const rs7000lcd::Frame& f, const char* const* rows, int n, int x0, int y0, int w)
{
    if (f.width < x0 + w || f.height < y0 + n) return false;
    for (int r = 0; r < n; r++)
        for (int x = 0; x < w; x++) {
            const char c = rows[r][x / 4];
            const int nib = std::isdigit(uint8_t(c)) ? c - '0' : c - 'a' + 10;
            if (((nib >> (3 - x % 4)) & 1) != (f.at(x0 + x, y0 + r) != 0)) return false;
        }
    return true;
}
// n characters of the Rename dialog's font at (x0, y0), 8 pixels apart; a cell that is none of them reads as '\x01'
std::string lcd_text(const rs7000lcd::Frame& f, int x0, int y0, int n)
{
    std::string s;
    if (f.width < x0 + 8 * n || f.height < y0 + 9) return s;
    for (int c = 0; c < n; c++) {
        uint8_t g[9];
        for (int y = 0; y < 9; y++) {
            g[y] = 0;
            for (int x = 0; x < 8; x++) if (f.at(x0 + 8 * c + x, y0 + y)) g[y] = uint8_t(g[y] | (0x80 >> x));
        }
        char ch = '\x01';
        for (int i = 0; i < 94; i++) if (std::memcmp(g, namefont::kNameGlyph[i], 9) == 0) { ch = namefont::kNameRing[i]; break; }
        s += ch;
    }
    return s;
}
}  // namespace

// what the key script checks on the LCD: page titles (x 26-89, y 3-11; Disk, Import, SmpSel), the Rename dialog and the name in it
// (NameFont.h), the import question (x 0-159, y 57-66) and the "4 IMPORT"
// label (a file, not a folder line, is selected), so that a key is pressed only where it does what the script means (FINDINGS 22)
bool Processor::ed_screen(Engine& e, const std::string& what)
{
    static const char* const disk[9] = {"c21c880f08020000", "2222900880020000", "2220900888020000", "2220a008887a4000", "221cc3e888828000",
                                        "2202a00888730000", "22029008880b0000", "22229008880a8000", "c21c880f08f24000"};
    static const char* const import[9] = {"c21c880200000000", "2222900200000010", "2220900200000010", "2220a00234f1cb38", "221cc3e22a8a2c90",
                                          "2202a0022a8a2810", "220290022af22810", "222290022a822810", "c21c88022a81c80c"};
    static const char* const ask[10] = {"ffffffffffffffffffffffffffffffffffffffff", "c000000000000000000000000000000000000000",
        "dfffffffffffffffffffffffffffffffffffffff", "ddf7ffffffdff0779ff8ffffffffffffffffffff", "ddf7ffffffdff7ffdff77fffffffffffffffffff",
        "ddf70c38d38ff7f7de3f7fffffffffffffffffff", "ddf755d74ddff0f7dddeffffffffffffffffffff", "ddf754375fdff7f7dc1dffffffffffffffffffff",
        "dff755f75fdff7f7ddffffffffffffffffffffff", "ddf755f8dfe7f7f7de1dffffffffffffffffffff"};
    static const char* const label[8] = {"0000000000", "fc7fffffff", "ee6dd1cc63", "cf6c96b5b7", "afed51b477", "876dd7b5b7", "ee6dd7cdb7", "fc7fffffff"};
    static const char* const box[10] = {
        "ffffffffffffffffffffffffffffffffffffffff", "c000000000000000000000000000000000000000", "dfffffffffffffffffffffffffffffffffffffff",
        "ddff7770f7fc3fe77ffffffffffffffdffffdfff", "ddff277777fddff77fffffffffffffffffffdfff", "ddff577777fdd7776ff56187f4e38e3ddd8e1fff",
        "ddff777777fc37775ff55d7ff35d75dddd75dfff", "ddff777777fdd7771ff55d8ff7c17c1ddd05dfff", "dfff777777fdd6776ff559f7f7df75fdeb7ddcff",
        "ddff7770f7fc397777fae50ff7e18e1df7861cff"};
    static const char* const smpsel[9] = {"c81c88070001c018", "2822880880022008", "2822880800020008", "2822500834f20708", "c83e23e72a89c888",
                                          "08222000aa882f88", "08222000aaf02808", "08222008aa822808", "0fa220072a81c708"};
    const rs7000lcd::Frame f = e.board->lcd_frame();
    if (what == "Disk") return lcd_rows(f, disk, 9, 26, 3, 64);
    if (what == "Import") return lcd_rows(f, import, 9, 26, 3, 64);
    if (what == "ImportFile") return lcd_rows(f, ask, 10, 0, 57, 160);
    if (what == "ImportLabel") return lcd_rows(f, label, 8, 200, 72, 40);
    if (what == "BulkBox") return lcd_rows(f, box, 10, 0, 57, 160);
    if (what == "SmpSel") return lcd_rows(f, smpsel, 9, 26, 3, 64);
    if (what == "RenameDlg") return lcd_text(f, 10, namefont::kY, 6) == "Rename";
    if (what.rfind("Name=", 0) == 0) {                 // Name=<hex>: the Rename dialog shows this name
        std::string want = namefont::unhex(what.substr(5));
        want.resize(namefont::kWidth, ' ');
        return lcd_text(f, namefont::kX, namefont::kY, namefont::kWidth) == want;
    }
    return false;
}

void Processor::ed_tick(Engine& e)
{
    a4000::Board& b = *e.board;
    const uint64_t ms = uint64_t(kCpuHz / 1000);      // machine cycles per ms
    int row, bit;
    while (e.ed_keys_on && e.ed_key_pos < e.ed_keys.size() && b.cycles() >= e.ed_key_at) {
        const std::string st = e.ed_keys[e.ed_key_pos++];
        auto fail = [&](const std::string& what) {
            { std::lock_guard<std::mutex> l(ed_m_); ed_keys_fail_ = what; }
            ed_keys_state_ = -1;
            e.ed_keys_on = false; e.ed_keys.clear(); e.ed_key_pos = 0; e.ed_step_tries = 0; e.ed_step_since = 0;
        };
        // U:screen:STEP - STEP unless the screen shows; T:page:KEY - KEY until the page is up (up to 4 times);
        // C:dialog:KEY:ms - KEY once the dialog shows (waits up to ms)
        if (st.size() > 2 && st[1] == ':' && st[0] == 'U') {
            const size_t c2 = st.find(':', 2);
            if (ed_screen(e, st.substr(2, c2 - 2))) continue;
            e.ed_keys[--e.ed_key_pos] = st.substr(c2 + 1);
            continue;
        }
        if (st.size() > 2 && st[1] == ':' && (st[0] == 'T' || st[0] == 'C')) {
            const size_t c2 = st.find(':', 2), c3 = st.find(':', c2 + 1);
            const std::string what = st.substr(2, c2 - 2), key = st.substr(c2 + 1, c3 == std::string::npos ? std::string::npos : c3 - c2 - 1);
            if (ed_screen(e, what)) {
                e.ed_step_tries = 0; e.ed_step_since = 0;
                if (st[0] == 'C') { e.ed_keys[--e.ed_key_pos] = key; e.ed_key_at = b.cycles() + ms * 250; }
                continue;
            }
            e.ed_key_pos--;                            // not yet: this step again
            bool give_up;
            if (st[0] == 'T') {
                give_up = e.ed_step_tries++ >= 4;
                if (!give_up && key_named(key, row, bit)) { b.set_key(row, bit, true); e.ed_key_up.push_back({b.cycles() + ms * 150, row, bit}); }
                e.ed_key_at = b.cycles() + ms * 800;
            } else {
                if (!e.ed_step_since) e.ed_step_since = b.cycles();
                give_up = b.cycles() - e.ed_step_since > ms * uint64_t(c3 == std::string::npos ? 3000 : std::atoi(st.c_str() + c3 + 1));
                e.ed_key_at = b.cycles() + ms * 40;
            }
            if (give_up) fail(what);
            continue;
        }
        if (st[0] == 'W') { e.ed_key_at = b.cycles() + ms * uint64_t(std::atoi(st.c_str() + 1)); continue; }
        if (st.size() > 2 && st[0] == 'D' && st[1] == ':') {   // D:ms - until no disk data has moved for ms (an import finished)
            if (e.machine_s - e.disk_last < std::atoi(st.c_str() + 2) / 1000.0) { e.ed_key_pos--; e.ed_key_at = b.cycles() + ms * 50; }
            continue;
        }
        if (st[0] == 'E' && st.find(':') != std::string::npos) {
            // an exact move goes one detent per 40 ms (quicker detents count more: the firmware's acceleration); a long one (to the
            // end of a list) may go fast
            const int i = std::atoi(st.c_str() + 1), d = std::atoi(st.c_str() + st.find(':') + 1);
            if (i >= 0 && i < 5 && std::abs(d) > 10) { e.enc_q[i] += d; e.ed_key_at = b.cycles() + ms * uint64_t(10 * std::abs(d) + 150); continue; }
            if (i >= 0 && i < 5 && d) {
                b.encoder(i, d > 0 ? 1 : -1);
                if (std::abs(d) > 1) e.ed_keys[--e.ed_key_pos] = "E" + std::to_string(i) + ":" + std::to_string(d > 0 ? d - 1 : d + 1);
            }
            e.ed_key_at = b.cycles() + ms * (std::abs(d) > 1 ? 40 : 150);
            continue;
        }
        if (st.rfind("KNOB", 0) == 0 && key_named(st, row, bit)) {
            const int k = std::atoi(st.c_str() + 4) - 1;
            b.set_key(row, bit, true);
            if (k >= 0 && k < 5) e.knob_release[k] = b.cycles() + ms * 150;
            e.ed_key_at = b.cycles() + ms * 300;
            continue;
        }
        if (key_named(st, row, bit)) { b.set_key(row, bit, true); e.ed_key_up.push_back({b.cycles() + ms * 150, row, bit}); }
        e.ed_key_at = b.cycles() + ms * 300;
    }
    for (size_t k = 0; k < e.ed_key_up.size();)
        if (b.cycles() >= e.ed_key_up[k].at) { b.set_key(e.ed_key_up[k].row, e.ed_key_up[k].bit, false); e.ed_key_up.erase(e.ed_key_up.begin() + long(k)); }
        else k++;
    if (e.ed_keys_on && e.ed_key_pos >= e.ed_keys.size() && e.ed_key_up.empty() && b.cycles() >= e.ed_key_at) {
        e.ed_keys_on = false; e.ed_keys.clear(); e.ed_key_pos = 0;
        ed_keys_state_ = 1;
    }
    // the editor's transfers: the "MIDI Bulk was received." box confirmed with knob 5, once, when it has stood for 0.3 s; a second push
    // while the firmware still stores the bulk is taken on the page under the box and leaves the firmware waiting, so the box gets another
    // only when it comes up again (or still stands 3 s after the push). Looked at every 50 ms.
    if (e.ed_mode && e.machine_s - e.ed_last_box >= 0.05) {
        e.ed_last_box = e.machine_s;
        if (!ed_screen(e, "BulkBox")) {
            if (e.ed_box_pushed >= 0) ed_boxes_done_++;
            e.ed_box_seen = e.ed_box_pushed = -1;
        }
        else {
            if (e.ed_box_seen < 0) e.ed_box_seen = e.machine_s;
            const bool due = e.ed_box_pushed < 0 ? e.machine_s - e.ed_box_seen >= 0.3 : e.machine_s - e.ed_box_pushed >= 3.0;
            if (due && !e.knob_release[4] && key_named("KNOB5", row, bit)) {
                b.set_key(row, bit, true);
                e.knob_release[4] = b.cycles() + ms * 150;
                e.ed_box_pushed = e.machine_s;
            }
        }
    }
}

void Processor::ed_mode(bool on)
{
    queue([on](Engine& e) {
        a4000::Board& b = *e.board;
        const uint32_t pa = protect_addr(b);
        if (on && !e.ed_mode) {
            e.ed_mode = true;
            b.set_midi_speed(8);                       // 16 loses bytes of a wave bulk
            if (pa) { e.ed_protect_saved = b.read8(pa); b.write8(pa, 0); }
        } else if (!on && e.ed_mode) {
            e.ed_mode = false;
            b.set_midi_speed(1);
            if (pa && e.ed_protect_saved >= 0) b.write8(pa, uint8_t(e.ed_protect_saved));
            e.ed_protect_saved = -1;
        }
    });
}

void Processor::ed_send(std::vector<uint8_t> bytes)
{
    queue([b = std::move(bytes)](Engine& e) { e.board->serial_input(std::string(b.begin(), b.end()), 0); });
}

void Processor::ed_receive(std::vector<uint8_t>& out)
{
    std::lock_guard<std::mutex> l(ed_m_);
    out.insert(out.end(), ed_in_.begin(), ed_in_.end());
    ed_in_.clear();
}

int Processor::ed_free_id() const
{
    std::vector<int> used;                              // (0 the hard-disk image's, 1 INTERNAL's, 4 the CD-ROM's)
    {
        std::lock_guard<std::mutex> l(media_m_);
        used = {kHdId, kInternalId, kCdId, media_.folder_id, scsi_own_.load()};   // (and the sampler's own, 6 unless SelfID was changed)
    }
    for (int k : {6, 5, 3, 2})                         // the highest free: the Import page takes the last mounted drive
        if (std::find(used.begin(), used.end(), k) == used.end()) return k;   // (the editor's own disk is replaced)
    return -1;
}

void Processor::ed_attach_disk(int id, std::shared_ptr<std::vector<uint8_t>> img)
{
    const int old = ed_disk_id_.exchange(id);
    queue([id, old, img](Engine& e) {
        if (old >= 0) e.board->detach_scsi(old);
        e.board->detach_scsi(id);
        e.board->attach_scsi_host(id, img->size(), [img](uint64_t o, uint8_t* d, size_t n) {
            const size_t have = o < img->size() ? size_t(std::min<uint64_t>(n, img->size() - o)) : 0;
            if (have) std::memcpy(d, img->data() + o, have);
            if (have < n) std::memset(d + have, 0, n - have);
        }, false, [img](uint64_t o, const uint8_t* src, size_t n) {
            if (o < img->size()) std::memcpy(img->data() + o, src, size_t(std::min<uint64_t>(n, img->size() - o)));
        });
    });
}

void Processor::ed_detach_disk()
{
    const int id = ed_disk_id_.exchange(-1);
    if (id >= 0) queue([id](Engine& e) { e.board->detach_scsi(id); });
}

void Processor::ed_keys(std::vector<std::string> steps)
{
    {
        std::lock_guard<std::mutex> l(ed_m_);
        ed_keys_fail_.clear();
    }
    ed_keys_state_ = 0;
    queue([this, st = std::move(steps)](Engine& e) {
        e.ed_keys = st; e.ed_key_pos = 0; e.ed_key_at = e.board->cycles(); e.ed_keys_on = true; e.ed_step_tries = 0; e.ed_step_since = 0;
        if (st.empty()) { e.ed_keys_on = false; ed_keys_state_ = 1; }
    });
}

int Processor::ed_keys_state(std::string& fail) const
{
    const int s = ed_keys_state_.load();
    if (s < 0) { std::lock_guard<std::mutex> l(const_cast<std::mutex&>(ed_m_)); fail = ed_keys_fail_; }
    return s;
}

void Processor::set_look(bool fb, look::Look l)
{
    (fb ? fb_contrast : lcd_contrast) = std::clamp(l.contrast, 0, 100);
    (fb ? fb_hue : lcd_hue) = std::clamp(l.hue, 0, 100);
    (fb ? fb_inv : lcd_inv) = l.inv;
    look_seq++;
}

void Processor::note_seen(int key, bool on)
{
    const uint32_t bit = 1u << (key & 31);
    auto& w = notes_[size_t((key >> 5) & 3)];
    if (on) w |= bit;
    else w &= ~bit;
}

bool Processor::quiet() const
{
    for (const auto& w : notes_) if (w.load()) return false;
    return now_ms() - loud_ms_.load() > 500;
}

void Processor::play_program(int n)
{
    const char m[2] = {char(0xC0), char(n & 0x7F)};
    queue([s = std::string(m, 2)](Engine& e) { e.board->serial_input(s, 0); });
}

void Processor::play_note(int key, bool on, int velocity)
{
    note_seen(key & 0x7F, on);
    const char m[3] = {char(on ? 0x90 : 0x80), char(key & 0x7F), char(on ? std::clamp(velocity, 1, 127) : 0)};
    queue([s = std::string(m, 3)](Engine& e) { e.board->serial_input(s, 0); });
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }

}  // namespace aseries

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new aseries::Processor(); }
