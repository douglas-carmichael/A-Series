// The A-Series VST3 instrument: one emulated A4000 / A5000 per plug-in instance.
//
// Threads.  The machine runs on the host's audio thread, in processBlock(), at its own 44.1 kHz; the output is resampled to the
// host's rate.  A boot thread builds the machine (reads the firmware, resets it, runs the first 12 s of machine time as fast as it
// goes, as build/aseries does) and hands it over; until then the plug-in plays silence.  While the host runs no audio (a stopped
// engine), a keeper thread runs the machine in real time so the panel stays alive.  The editor talks to the machine only through
// the event queue and the published panel state below; disk and floppy changes are queued as commands that the thread running
// the machine applies between two slices.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>

#ifdef HAS_CLAP_JUCE_EXTENSIONS
#include <clap-juce-extensions/clap-juce-extensions.h>
#endif

#include "LcdLook.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "AdcIn.h"
#include "DacModel.h"
#include "EepromSync.h"
#include "EncMidi.h"
#include "Media.h"

namespace a4000 { class Board; }

namespace aseries {

// Setup: kept for every instance and project in %APPDATA%\A-Series\A-Series.settings (A5005\A5005.settings before m40: moved over once)
struct Settings {
    juce::String fw_folder;                            // 0475mst1.pgm (and 0475slv1.pgm for the A5000)
    juce::String library;                              // the file browser's folder: floppies, zips, CD and disk images, samples (and
                                                       // where INTERNAL's backups go); before m47 three: image, floppy, browse folder
    juce::String scsi_folder;                          // a host folder as a SCSI hard disk
    int scsi_id = 2;                                   // its id: 2, 3, 5 or 6 (0: the hard-disk image, 1: INTERNAL, 4: the CD-ROM)
    int scsi_mb = 0;                                   // the size of a new disk (INTERNAL, the folder drive) in MB; 0 = Auto
    bool a5000 = true;                                 // the machine: A5000 (needs 0475slv1.pgm) or A4000
    int simm = 128;                                    // MB of SIMMs: 0, 32, 64, 128
    bool writeback = true;                             // the A4000's changes go back into floppy and disk image files
    bool turbo_boot = true;                            // the first 12 s of machine time as fast as possible
    bool fast_load = true;                             // while a disk is read or written, the machine runs as fast as it can (sound paused)
    bool multi_out = false;                            // Multiple Audio Out: what a new instance starts with (the last choice)
    bool dac_model = true;                             // the output DACs modelled (DacModel.h): their filter and analogue stage
                                                       // to the host's rate, and the board's output mutes; off: the plain resampler
    juce::String enc_midi;                             // the encoders' MIDI learn (EncMidi::save)
    juce::StringArray floppy_lib;                      // the Floppy Manager's library: images inserted from anywhere (the browser's RECENT)
};

// what the panel shows (published by the thread running the machine, ~30 times a second)
struct PanelOut {
    std::vector<uint8_t> lcd = std::vector<uint8_t>(320 * 80, 0);   // 1 = dark
    uint32_t lcd_seq = 0;
    uint32_t leds = 0;                                 // bit n = key n (F1..F6, COMMAND, ASSIGNABLE, AUDITION, PLAY .. UTILITY)
    bool floppy_busy = false;
};

struct PanelEvent {
    enum Kind { Key, Enc, KnobPush } kind;
    int a = 0, b = 0;                                  // Key: code 0..18, down; Enc: index, delta; KnobPush: index
};

class Processor : public juce::AudioProcessor,
                  private juce::VST3ClientExtensions
#ifdef HAS_CLAP_JUCE_EXTENSIONS
                , public clap_juce_extensions::clap_juce_audio_processor_capabilities
#endif
{
public:
    Processor();
    ~Processor() override;

    // ---- juce::AudioProcessor ----
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::VST3ClientExtensions* getVST3ClientExtensions() override { return this; }
    bool getPluginHasMainInput() const override { return !JucePlugin_IsSynth; }   // VST3: kAux (sidechain) on instrument, kMain on A-Series FX
#ifdef HAS_CLAP_JUCE_EXTENSIONS
    bool isInputMain(int port) override { return port == 0 && !JucePlugin_IsSynth; }   // CLAP: aux on instrument, main on A-Series FX
#endif
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "A-Series"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ---- for the editor (message thread) ----
    enum class Status { Idle, NeedFirmware, Booting, Running, Failed };
    Status status() const { return status_.load(); }
    juce::String status_text() const;
    Settings settings() const;
    void set_settings(const Settings& s, bool reboot);  // saved; reboot: the machine is built again
    void restart();                                     // power cycle (keeps the disks)
    void push(const PanelEvent& e);
    std::vector<PanelEvent> take_events();
    void pull(PanelOut& out, uint32_t have_seq) const;  // copies what changed
    std::atomic<double> master_vol{0.7}, rec_vol{0.5};  // the panel's knobs (saved with the project)
    std::atomic<int> editor_width{0};                   // the window's width (saved with the project)

    // ---- the disks (the file browser's FILES and DRIVES pages; every one keeps what the A4000 writes to it)
    // The bus: SCSI 0 a hard-disk image, 1 INTERNAL (always there), the folder drive on its id (2, 3, 5, 6), 4 a CD-ROM image.
    static constexpr int kHdId = 0, kInternalId = 1, kCdId = 4;
    // a file of the library, as it is: a floppy image into the drive, a CD image on SCSI 4, a disk image on SCSI 0; a zip (or any other
    // file: a WAV, say) as a floppy made of its files when they fit, its changes saved to NAME.img beside it, else as a hard-disk
    // image NAME.hds made beside it (the zip itself is never changed; NAME.img / NAME.hds, once there, are what it loads from then on)
    juce::String open_file(const juce::File& f);       // a note for the browser's footer
    // what open_file would do with f: "FLOPPY", "FLOPPY (NAME.img)", "HARD DISK", "HARD DISK (NAME.hds)" ("" for an image)
    juce::String plan_for(const juce::File& f) const;
    juce::String insert_floppy(const juce::File& f);   // a floppy image
    juce::String eject_floppy();
    juce::String add_floppy(const juce::File& f);      // the Floppy Manager's Insert: into the library and the drive
    void clear_floppy_library();                       // the library emptied (the files stay; the floppy in the drive stays)
    juce::String mount_hd(const juce::File& f);        // SCSI 0
    juce::String mount_cd(const juce::File& f);        // SCSI 4
    juce::String unmount(int id);                      // SCSI 0 or 4
    juce::String floppy_name() const;                  // "" = empty
    juce::File floppy_file() const;                    // the file its changes go to (an image; NAME.img for a zip's floppy)
    juce::String hd_name() const;
    juce::String cd_name() const;
    juce::String folder_name() const;                  // the folder drive's folder ("" = none)
    juce::String internal_info() const;                // "INTERNAL 256 MB" (or why it is not there)
    juce::File internal_file() const;
    juce::String backup_internal();                    // a copy into the library: "INTERNAL 2026-11-19 1432.hds"
    juce::String new_internal();                       // INTERNAL backed up, then made again empty (at the size of a new disk)
    juce::String folder_writeback_now();               // the folder drive back into its folder now
    juce::String backup_dir_name() const { return backup_dir().getFullPathName(); }
    juce::String last_note() const;
    void note(const juce::String& s);

    static juce::File settings_dir();

    // ---- the editor's link to the firmware (EditorModel, any thread; as build/aseries's ed-* commands) ----
    // While ed_mode is on, MIDI port A runs 8 times faster, Bulk Protect is off, the firmware's "MIDI Bulk was received." box is
    // confirmed (knob 5), and MIDI OUT goes to the editor (ed_receive) instead of the host.
    void ed_mode(bool on);
    void ed_send(std::vector<uint8_t> bytes);           // to MIDI IN A (the editor's SysEx)
    void ed_receive(std::vector<uint8_t>& out);         // MIDI OUT collected for the editor (appended)
    bool is_a5000() const { return a5000_.load(); }
    bool running() const { return status_.load() == Status::Running; }
    int ed_free_id() const;                             // a SCSI id for the transfer disk: the highest free of 6, 5, 3, 2 (-1: none)
    void ed_attach_disk(int id, std::shared_ptr<std::vector<uint8_t>> image);   // the editor's transfer disk, for its import only
    void ed_detach_disk();                              // (off the bus again once the import is done)
    void ed_keys(std::vector<std::string> steps);       // a key script (build/aseries's ed-keys); then ed_keys_state
    int ed_keys_state(std::string& fail) const;         // 0 running, 1 done, -1 failed (fail: what did not come up)
    int ed_boxes_done() const { return ed_boxes_done_.load(); }   // "MIDI Bulk was received." boxes confirmed and gone so far
    void play_program(int n);                           // 0..127, as a program change on MIDI channel 1: what play_note plays
    void play_note(int key, bool on, int velocity = 100);   // the editor's keyboard: MIDI channel 1 into MIDI IN A
    // for the editor's keyboard and meter: the notes sounding (the host's and the editor's) and the output's peaks since last asked
    bool note_held(int key) const { return (notes_[size_t(key >> 5)].load() >> (key & 31)) & 1; }
    bool quiet() const;                                 // no note held and nothing heard for half a second: running ahead is not noticed
    float take_peak(int ch) { return peak_[size_t(ch)].exchange(0.0f); }
    // fast transfers: while the editor reads the sampler's memory (or brings files in) the machine runs as fast as it can, as for a
    // disk (Settings::fast_load); each turbo(true) is matched by a turbo(false)
    void turbo(bool on) { turbo_req_ += on ? 1 : -1; }
    bool loading() const { return loading_.load(); }    // running ahead now (a disk, or the editor)
    std::atomic<bool> editor_on{false};                 // the editor's window open (saved with the project)
    // Settings' Multiple Audio Out: the AIEB1 I/O board (src/aieb1.hpp) on the machine and its outputs on the plug-in's buses 2-5:
    // AS1/AS2, AS3/AS4, AS5/AS6, DIGITAL OUT.  The host turns those buses on.  Saved with the project; the last choice is a new
    // instance's default.  At once (the firmware routes AsgnOut and DIG&OPT whether or not the board is there).
    std::atomic<bool> multi_out{false};
    void set_multi_out(bool on);
    static constexpr int kAuxBuses = 5;   // AS1-AS2, AS3-AS4, AS5-AS6, Digital Out (the AIEB1), AsgnOut L&R (built in)
    static const char* const kAuxBusNames[kAuxBuses];
    // the editor's window, as RS7007's Piano Roll: where it is (screen), its size in the editor's own units, and Size (% of the
    // panel's scale)
    // the displays' look (Settings: LCD, File Browser), saved with the project, as RS7007's LCD Contrast
    std::atomic<int> lcd_contrast{50}, lcd_hue{0}, fb_contrast{50}, fb_hue{100};
    std::atomic<bool> lcd_inv{false}, fb_inv{true};
    std::atomic<uint32_t> look_seq{0};                  // changed: the panel redraws
    look::Look lcd_look() const { return {lcd_contrast.load(), lcd_hue.load(), lcd_inv.load()}; }
    look::Look fb_look() const { return {fb_contrast.load(), fb_hue.load(), fb_inv.load()}; }
    void set_look(bool fb, look::Look l);
    void remember_look();                              // the current look into the settings file: the start of new instances
    std::atomic<int> ed_x{-1}, ed_y{-1}, ed_w{1280}, ed_h{820}, ed_size{100};
    std::atomic<int> ed_split{46};                     // the editor: how much of its height the map has (%)
    std::atomic<int> set_size{0};                      // Settings' window: its Size in % (0: as the panel, the first time)

private:
    void note_seen(int key, bool on);
    std::array<std::atomic<uint32_t>, 4> notes_{};
    std::array<std::atomic<float>, 2> peak_{};
    std::atomic<int64_t> loud_ms_{0};
    static BusesProperties make_buses();               // the main pair and the AIEB1's four (Multiple Audio Out)
    struct Engine;
    using Command = std::function<void(Engine&)>;
    void start_boot();
    void stop_engine();
    void boot_main(Settings s, uint64_t gen);
    void run_slice(Engine& e, double seconds, std::vector<float>* audio, juce::MidiBuffer* midi_out);
    void apply_inputs(Engine& e);
    void publish(Engine& e, bool force);
    void keeper_main();
    void queue(Command c);
    void load_settings();
    void save_settings();
    void attach_media(Engine& e);
    void floppy_back(Engine& e, bool force, bool sync = false); // a written floppy back into its file (thread running the machine)
    void capture_eeprom(Engine& e, bool force);        // wait-free EEPROM snapshot (skips mid-I2C writes unless force)
    void flush_eeprom(bool force);                     // write pending EEPROM snapshot to disk (non-audio threads only)
    juce::String open_made(const juce::File& f);       // open_file for a zip or another file
    void open_internal();                              // INTERNAL found (or made) and locked for this instance (boot thread)
    bool take_internal(int n);
    void release_internal();
    void use_internal(int n);                          // the project's INTERNAL n (setStateInformation)
    juce::File backup_dir() const;                     // where INTERNAL's backups go: the library (else the settings folder)
    void ed_tick(Engine& e);                            // the editor's key script and bulk box (thread running the machine)
    bool ed_screen(Engine& e, const std::string& what);

    std::mutex ed_m_;
    std::vector<uint8_t> ed_in_;                        // MIDI OUT for the editor
    std::atomic<int> ed_keys_state_{1};
    std::atomic<int> ed_boxes_done_{0};
    std::string ed_keys_fail_;                          // guarded by ed_m_
    std::atomic<int> ed_disk_id_{-1};
    std::atomic<int> scsi_own_{7};                     // the sampler's own SCSI id, as last published
    std::atomic<bool> a5000_{false};
    std::atomic<int> turbo_req_{0};
    std::atomic<bool> loading_{false};
    bool fast_now(Engine& e);                           // run ahead now? (thread running the machine)

    // the audio thread's own: the sound around blocks with no sound (fade out from the last sample, back in where it starts again)
    bool au_quiet_ = false;
    float au_last_[2] = {};
    int au_fade_in_ = 0;
    bool au_fade_wait_ = false;
    double au_hold_until_ = 0;
    mutable std::mutex settings_m_;
    Settings settings_;

    std::atomic<Status> status_{Status::Idle};
    juce::String status_msg_, note_;
    mutable std::mutex status_m_;

    std::unique_ptr<Engine> eng_;                      // guarded by eng_m_
    std::mutex eng_m_;
    std::thread boot_;
    std::atomic<bool> boot_abort_{false};
    std::atomic<uint64_t> gen_{0};

    // the disks (message thread decides, the thread running the machine attaches)
    struct Media {
        std::vector<uint8_t> floppy;
        juce::File floppy_file;                        // where the floppy's changes go (an image; NAME.img for a zip's, made when written)
        juce::File floppy_from;                        // the zip (or other file) a made floppy came from
        std::shared_ptr<ImageFile> hd;                 // SCSI 0
        juce::File hd_path;
        std::shared_ptr<a4000::CdImage> cd;            // SCSI 4
        juce::File cd_path;
        std::shared_ptr<ImageFile> internal;           // SCSI 1
        juce::File internal_path;
        juce::String internal_err;
        std::shared_ptr<FolderDrive> folder;
        int folder_id = -1;
    } media_;
    std::unique_ptr<juce::InterProcessLock> internal_lock_;   // INTERNAL n is one instance's (the n-th instance open at once)
    int internal_n_ = 0;
    mutable std::mutex media_m_;

    std::vector<Command> commands_;
    std::mutex commands_m_;
    std::vector<PanelEvent> events_;
    std::mutex events_m_;
    PanelOut out_;
    mutable std::mutex out_m_;

    EepromSync eeprom_sync_;
    bool eeprom_write_failed_ = false;                 // guarded by EepromSync::flush() serialization

    double host_rate_ = 44100;
    // the output DAC model (Settings::dac_model): designed for the host's rate in prepareToPlay, run by the audio thread; the main
    // pair and the 10 aux channels (in step) through one filter
    static constexpr int kDacChannels = 12;
    std::atomic<bool> dac_model_{true};
public:
    EncMidi enc_midi;                                  // right-click an encoder: MIDI learn (EncMidi.h); the panel starts it
    void flush_enc_midi();                             // (message thread) a new assignment goes into the settings file
private:
    dacmodel::Resampler dac_;
    const void* dac_eng_ = nullptr;                    // the engine dac_ last ran for (a new one: its history cleared)
    bool dac_was_on_ = false;
    std::vector<float> dac_in_;                        // the fifo, a channel after another
    std::atomic<int64_t> last_block_ms_{0};
    std::atomic<bool> keeper_quit_{false};
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::thread keeper_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Processor)
};

}  // namespace aseries
