// The editor's side of the conversation with the firmware, as the page's editor (web/aseries_editor.js) has it: the A4000/A5000 SysEx
// (docs/FINDINGS.md 21) - bulk dump requests to read (object list, programs, sample banks, samples), parameter changes (object
// select + object edit) to edit, object link changes to put samples into programs or take them out - and WAV / AIFF files brought in
// through an emulated SCSI disk and the firmware's own import (DISK, Import) driven by a key script (FINDINGS 22).
//
// The transfers run one after the other on the model's own thread (the page's job chain); what they learn goes into the state
// below (guarded by `m`), and the view is told on the message thread (on_change / on_status).
#pragma once

#include <juce_core/juce_core.h>

#include "FxHost.h"
#include "ZoneTemplate.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace aseries {

class Processor;

// ---- the tables (EditorData.inc, generated from the page's editor) ----
struct SampleParam { int p2; const char* label; int off, size, sgn, min, max; const char* group; int note, both, bit, bits, sub, sub2; };
// bit >= 0: two bits of the byte at off (the value, then "as the sample"); page: the sampler's EASY EDIT page it is on
struct EasyParam { int p4; const char* label; int off, min, max, note, bit; const char* page; };
struct LabelSet { const char* const* v; int n; };
struct ProgParam { int p2, p3, p4; const char* label; int min, max; const char* tab; int a5000, labels; const char* fmt; int pfunc; };
struct FxCommon { int p4; const char* label; int min, max, labels; const char* fmt; };
struct FxParamDef { const char* name; int min, max; };
struct FxTypeDef { const char* name; int first, count; };

namespace ed {
const std::vector<SampleParam>& sample_params();
const std::vector<EasyParam>& easy_params();
const std::vector<ProgParam>& prog_params();
const std::vector<FxCommon>& fx_common();
int fx_type_count();
const FxTypeDef& fx_type(int t);                       // (an unknown type: Through)
const FxParamDef& fx_param(const FxTypeDef& t, int k);
const std::vector<int>& fx_order();
const LabelSet& label_set(int i);

juce::String note_name(int k);                         // Yamaha numbering: 60 = C3
// how a value shows: names (a choice) or text; `choices` is set when the parameter is a choice between names
struct Show {
    std::function<juce::String(int)> text;             // empty: the number
    const char* const* labels = nullptr;
    int nlabels = 0;
    bool list = false;                                 // text() names a short list: a drop-down, not a knob
};
Show sample_show(const SampleParam& p);
Show easy_show(const EasyParam& p);
// an easy edit setting in its byte of the block, and that byte with the setting changed (-1: as the sample)
int easy_decode(const EasyParam& p, uint8_t byte);
uint8_t easy_encode(const EasyParam& p, uint8_t byte, int v);
Show prog_show(const ProgParam& p, const std::vector<int>& fx_types);
Show fx_common_show(const FxCommon& p);
Show fx_show(const char* name, int min, int max);
juce::String pfunc_name(int v, const std::vector<int>& fx_types);
}  // namespace ed

class EditorModel {
public:
    explicit EditorModel(Processor& p);
    ~EditorModel();

    // ---- what the editor knows of the sampler's memory (lock `m` to read) ----
    struct Entry { std::string name; int type = 16; std::vector<uint8_t> ee; };   // ee: the 56-byte easy edit block
    struct Program { std::string name; std::vector<Entry> entries; bool empty = false, unread = false; };   // unread: its dump is still to come
    struct Sample { std::vector<uint8_t> block; std::string wave, wave_r; bool stereo = false; };   // block: 224 bytes; wave_r: the R wave
    struct Bank { std::vector<uint8_t> block; uint32_t enable[3] = {}; std::vector<std::string> members; };
    struct ProgParams { std::map<std::string, int> v; std::vector<std::vector<int>> fx; std::vector<std::vector<bool>> fx_have; };
    struct Object { int type; std::string name; };
    struct Zone {
        int idx; std::string sample, bank; int orig, k0, k1, v0, v1;
        struct { int kl, kh, vl, vh; } raw, lim;
    };
    struct Sel { std::string sample; int idx = -1; };

    std::recursive_mutex m;
    std::vector<Object> objects;
    std::map<std::string, Program> programs;           // "001".."128"
    std::map<std::string, Sample> samples;
    std::map<std::string, Bank> banks;
    std::map<std::string, ProgParams> pparams;
    std::string prog;                                  // the program shown
    Sel sel;                                           // the zone selected (sample, entry index)
    bool a5000() const { return model_ == "0475"; }
    int nfx() const { return a5000() ? 6 : 3; }

    std::vector<Zone> zones(const std::string& prog_no);   // (lock m)
    bool bank_enabled(const Bank* b, int p2) const;
    static int read_param(const SampleParam& p, const std::vector<uint8_t>& block);
    bool current_param(const Zone& z, const SampleParam& p, int& out);   // the value the zone has now (the bank's when it overrides)
    static std::string pkey(const std::vector<int>& P);

    // ---- what the view asks for (message thread); each runs as a job ----
    void read_all();
    void select_program(const std::string& n);
    void set_param(const Zone& z, const SampleParam& p, int v);
    void set_easy(const std::string& prog_no, int idx, const EasyParam& e, int v);
    // The set_* calls show at once (the state above changes before they return) and are sent in the background; while one waits to be
    // sent, a newer value of the same parameter takes its place, so a knob can be dragged live at whatever pace the sampler takes.
    void set_zone_range(const std::string& prog_no, const Zone& z, int kl, int kh, int vl, int vh, int orig);   // a zone moved from z.raw
    void read_program_params(const std::string& prog_no);
    void read_program_again(const std::string& prog_no) { job([this, prog_no] { read_program(prog_no); }); }
    void set_prog_param(const std::string& prog_no, std::vector<int> P, int value, int size);
    void set_fx_param(const std::string& prog_no, int e, int k, int value);
    void set_fx_type(const std::string& prog_no, int e, int type);
    // values of a program's effects and audio input that the host's automation has set (FxHost): shown, not sent again; true: any was new
    bool host_changed(const std::string& prog_no, const std::vector<FxHost::Change>& c);
    // done: what the status line shows when it worked (otherwise it goes blank)
    void link(const std::string& prog_no, const std::string& name, int type, bool on, const std::string& done = "");
    // a sample or bank put back into a program with the settings it had there (its easy edit block): undoes a removal
    void relink(const std::string& prog_no, const Entry& was);
    // an effect's type and the values it had (undoes a type change: the sampler loads the type's own settings)
    void restore_fx(const std::string& prog_no, int e, int type, const std::vector<int>& values, const std::vector<bool>& have);
    std::map<std::string, std::string> bank_of;        // a sample that is a member of a bank -> its bank (the sampler only links the bank)
    std::string bank_of_sample(const std::string& sample) { std::lock_guard<std::recursive_mutex> l(m); auto it = bank_of.find(sample); return it == bank_of.end() ? std::string() : it->second; }
    bool in_program(const std::string& prog_no, const std::string& name, int type);
    void import_files(std::vector<juce::File> files, const std::string& prog_no, int key);
    bool reading_params(const std::string& prog_no) const { return reading_pp_ == prog_no; }
    // reads the zone's wave from the sampler and sets its start, end and loop: 0 trims the silence, 1 also loops the whole of what is
    // left (phrases), 2 also finds a sustain loop (tones), 3 loops whole 4/4 bars from the first hit (beats) at `bpm` (0: the tempo
    // found in the sound); then puts the sample into a new program named after it, ready to play
    enum AutoMode { TrimOnly = 0, LoopWhole = 1, SustainLoop = 2, LoopBars = 3 };
    void auto_trim_loop(const Zone& z, int mode, int bpm = 0);
    // the loop (or the whole sample without one) cut into `slices` and put together again in another order, some slices changed as
    // `variation` says (as the sampler's LoopRmx page: 0 Normal1, 1 Normal2, 2 Reverse1, 3 Reverse2, 4 Break, 5 LoFi, 6 Pitch, 7 Gate);
    // the result comes in as a new looped sample which takes the place of the original in the program (the original stays in memory)
    void loop_remix(const Zone& z, int variation, int slices);
    // a sample renamed (up to 16 characters) through the firmware's own Rename dialog, which keeps it where programs and banks use it;
    // a program renamed (up to 8) by its dump sent back with the new name
    void rename_sample(const std::string& from, const std::string& to);
    // the sample's waves (L, and R when it is stereo) read into `waves` for the wave editor, unless they are there
    using Wave = std::shared_ptr<const std::vector<int16_t>>;
    void load_wave(const std::string& sample);
    std::atomic<bool> dump_waves{false};               // always ask the firmware for a wave (the tests compare the two ways)
    std::atomic<int> waves_direct{0};                  // waves read straight from the sample memory
    Wave wave(const std::string& wave_name) { std::lock_guard<std::recursive_mutex> l(m); auto it = waves.find(wave_name); return it == waves.end() ? Wave() : it->second; }
    bool loading_wave(const std::string& sample) { std::lock_guard<std::recursive_mutex> l(m); return wave_loading_ == sample; }
    bool wave_failed(const std::string& sample) { std::lock_guard<std::recursive_mutex> l(m); return wave_failed_ == sample; }
    std::map<std::string, Wave> waves;                 // by wave name (lock m)
    // the part of the sample that plays, cut into `slices` equal pieces (0: at its hits), each a new sample on its own key from `key`
    // up, in a new program named after the sample
    void slice_to_keys(const Zone& z, int slices, int key);
    // a new program without samples that plays the audio input, in stereo, through effects 1, 2 and 3 in turn; done gets its number
    // (message thread)
    struct LiveChain { const char* title; const char* name; const char* fx[3]; };   // name: the program's (8 characters); fx: effect types
    static const std::vector<LiveChain>& live_chains();
    void make_live_fx(int chain, std::function<void(const std::string&)> done);
    void rename_program(const std::string& prog_no, const std::string& to);

    // a sample taken out of a bank, or put into one, with the sampler's bank-link message (58 04); an unlinked sample stays in memory
    void remove_from_bank(const std::string& bank, const std::string& sample);
    void add_to_bank(const std::string& bank, const std::string& sample);
    std::vector<std::string> samples_in_no_bank();      // what add_to_bank takes (a sample is in one bank at most)

    // ---- pages and samples to files ----
    // What a page carries to another zone: not the key and velocity range and the original key (Mapping), nor the whole Wave page (start,
    // end and loop are in samples of this wave).
    static bool group_copyable(const std::string& group);
    static bool param_copyable(const SampleParam& p);
    // a page of a zone's sample settings as a text file (ZoneTemplate.h), and one read back: the page's name and its values as (index in
    // ed::sample_params(), value), or "" with err
    bool save_page_file(const Zone& z, const std::string& group, const juce::File& f, std::string& err);
    static std::string load_page_file(const juce::File& f, std::vector<std::pair<int, int>>& values, std::string& err);
    // the sample's wave as a 16-bit WAV (stereo as two channels) with its sampling rate, original key and, when it loops, the loop
    void export_sample(const std::string& sample, const juce::File& f);

    std::function<void()> on_change;                   // message thread: render again
    std::function<void(const juce::String&, bool)> on_status;   // message thread: text, busy
    void status(const juce::String& t, bool busy);

private:
    using Bytes = std::vector<uint8_t>;
    using Match = std::function<bool(const Bytes&)>;
    void job(std::function<void()> fn, std::function<void(const std::string&)> on_error = {});   // (one after the other)
    void edit_job(const std::string& key, std::function<void()> local, std::function<void()> send);
    bool param_local(const Zone& z, const SampleParam& p, int v, std::string& target, int& ttype);   // false: the sample is not known
    void param_send(const std::string& target, int ttype, const SampleParam& p, int v);
    void name_program(const std::string& no, const std::string& name);   // (its first 8 characters) by its own dump sent back
    std::string empty_program();                       // the first program with nothing in it; throws when there is none
    void worker();
    void changed();
    void midi(const Bytes& b);
    Bytes wait_for(const Match& match, int ms);        // throws on timeout
    std::vector<Bytes> wait_all(const std::vector<Match>& ms, int timeout_ms);   // (missing replies left empty)
    void pump(int wait_ms);                            // reads MIDI OUT into whole SysEx messages
    void sleep_ms(int ms);

    Bytes request_bulk(const std::string& kind, const std::string& name, int tries = 2);
    void identify();
    void read_all_job();
    void read_program(const std::string& n);
    void read_rest(int gen);                           // the programs still unread, one job each; the sound goes on
    std::atomic<int> read_gen_{0};
    Sample& read_sample(const std::string& name, bool force = false);
    Bank& read_bank(const std::string& name, bool force = false);
    void read_bank_members(const std::string& name);    // the members only (fills bank_of), not the samples' own dumps
    void load_program_objects(const std::string& n);
    std::map<std::string, int> request_params(const std::string& prog_no, const std::vector<std::pair<std::vector<int>, bool>>& list);
    std::vector<int> read_fx_params(const std::string& prog_no, int e, int type, std::vector<bool>* have);
    void read_program_params_job(const std::string& prog_no);
    void set_param_now(const Zone& z, const SampleParam& p, int v);
    std::vector<std::string> import_job(const std::vector<juce::File>& files, const std::string& prog_no, int key);
    std::vector<int16_t> read_wave(const std::string& wave);   // the 16-bit words of a wave
    void send_bulk(const std::string& kind, const std::string& name, const Bytes& data);   // a bulk dump to the sampler (Bulk Protect off)
    std::string program_for(const std::string& sample);   // a new program (the first empty one) named after the sample, with only it
    void auto_trim_loop_job(const Zone& z, int mode, int bpm);
    void loop_remix_job(const Zone& z, int variation, int slices);
    std::string run_keys(const std::vector<std::string>& steps, int timeout_ms);   // a key script to its end: "" or what failed
    void rename_sample_job(const std::string& from, const std::string& to);
    void bank_link_job(const std::string& bank, const std::string& sample, bool on);
    void rename_program_job(const std::string& prog_no, const std::string& to);

    Processor& proc;
    std::string model_ = "0474";
    std::thread thread_;
    std::mutex q_m_;
    std::condition_variable q_cv_;
    std::deque<std::function<void()>> q_;
    struct Edit { std::function<void()> local, send; };
    std::map<std::string, Edit> edits_;                // (q_m_) the newest value of each parameter still to be sent
    uint64_t epoch_ = 0;                               // (q_m_) an edit never moves ahead of another kind of job
    std::atomic<bool> change_posted_{false};
    std::string wave_loading_, wave_failed_;           // (lock m)
    bool quit_ = false, ed_on_ = false;
    uint64_t ed_gen_ = 0;
    std::deque<Bytes> inbox_;                          // whole SysEx messages not yet waited for (worker thread)
    Bytes in_buf_;
    std::string reading_pp_;
    juce::WaitableEvent idle_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace aseries
