// Lyrics Viewer - shows .txt files (lyrics, chords, notes) on the MPC touch screen.
//
// Signal flow: audio in -> audio out, unchanged. The plugin does no audio work.
//
// How the text gets on screen: the skin (Plugin Skins/TUI.json) has labels bound to
// parameters 5..36 ("Line 1".."Line 32") and 37..60 ("Row 1".."Row 24"). Their value
// text (formatValue) is the lyrics line or file name to show. When the text changes,
// a background thread asks the MPC to redraw (requestDisplayUpdate).
//
// Every font size shows two columns, and every font size wraps lines at the same width:
//   Small  2 x 16 = 32 lines
//   Medium 2 x 12 = 24 lines
//   Large  2 x  9 = 18 lines
//
// Parameters (order and ids are permanent, projects depend on them):
//   0 font    Font    Small / Medium / Large
//   1 file    File    which file (1..1000) in the file list
//   2 scroll  Scroll  first line shown (1..500)
//   3 title   Title   name of the open file (shown on the FILE tile)
//   4 status  Status  "first-last of total" (shown on the SCROLL tile)
//   5..36     Line N  lyrics lines
//   37..60    Row N   file names on the FILES page
//
// Where files come from: a folder called Lyrics at the top of the drive (next to the
// "VST2 Plugins" folder), and Content/Lyrics inside the plugin folder. Folders are
// re-read every 2 seconds, so new files show up by themselves.

#include "mpc_plugin.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <dirent.h>
#include <sys/stat.h>

namespace {

// The framework writes at most 31 characters (+ NUL) into the MPC's text buffers.
constexpr int kLineWidth   = 31;
constexpr int kNumLines    = 32;
constexpr int kNumRows     = 24;
constexpr int kMaxFiles    = 1000;               // skins/TUI.json has one FILES button per file: tools/file_pages.py
constexpr int kScrollSteps = 500;
constexpr int kVisible[3]  = { 32, 24, 18 };     // lines on screen per font size (two columns each)
constexpr int kMinVisible  = 18;
constexpr int kMaxDocLines = kScrollSteps - 1 + kMinVisible;   // last line reachable with every font
constexpr size_t kMaxFileBytes = 1024 * 1024;
constexpr int kRescanMs    = 2000;
constexpr int kPickSettleMs = 100;               // a File change must hold this long before it opens

enum
{
    P_FONT = 0, P_FILE = 1, P_SCROLL = 2, P_TITLE = 3, P_STATUS = 4,
    P_LINE0 = 5, P_ROW0 = P_LINE0 + kNumLines, P_COUNT = P_ROW0 + kNumRows
};

enum class State { None, Ok, Missing, Unreadable, Empty };

// ---------------------------------------------------------------------------
// Text: UTF-8 (falling back to Windows-1252) to plain ASCII
// ---------------------------------------------------------------------------

const char kLatin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";   // U+00C0..U+00FF
const char kLatinExtA[] =                                                                   // U+0100..U+017F
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLl"
    "NnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
static_assert(sizeof(kLatin1) == 64 + 1, "kLatin1 covers U+00C0..U+00FF");
static_assert(sizeof(kLatinExtA) == 128 + 1, "kLatinExtA covers U+0100..U+017F");

const uint16_t kCp1252[32] = {   // Windows-1252 bytes 0x80..0x9F as Unicode (0 = unused)
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178
};

void appendFolded(std::string& out, uint32_t c)
{
    if (c >= 0x20 && c < 0x7F) { out += (char)c; return; }
    if (c == '\t') { out += ' '; return; }
    if (c < 0x20 || c == 0x7F || (c >= 0x80 && c < 0xA0) || c == 0xFEFF || c == 0x200B || c == 0xAD) return;
    switch (c)
    {
        case 0xA0: case 0x2002: case 0x2003: case 0x2009: case 0x202F: out += ' '; return;
        case 0xC6: out += "AE"; return;
        case 0xE6: out += "ae"; return;
        case 0xDF: out += "ss"; return;
        case 0x152: out += "OE"; return;
        case 0x153: out += "oe"; return;
        case 0x2018: case 0x2019: case 0x201A: case 0x201B: case 0x2032: case 0xB4: out += '\''; return;
        case 0x201C: case 0x201D: case 0x201E: case 0x2033: case 0xAB: case 0xBB: out += '"'; return;
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212: out += '-'; return;
        case 0x2026: out += "..."; return;
        case 0x2022: case 0xB7: out += '*'; return;
        case 0x2039: out += '<'; return;
        case 0x203A: out += '>'; return;
        case 0x192: out += 'f'; return;
        case 0x2C6: out += '^'; return;
        case 0x2DC: out += '~'; return;
        case 0x2122: out += "TM"; return;
        case 0xA9: out += "(c)"; return;
        case 0xAE: out += "(R)"; return;
        case 0xA1: out += '!'; return;
        case 0xBF: out += '?'; return;
        case 0x218: out += 'S'; return;
        case 0x219: out += 's'; return;
        case 0x21A: out += 'T'; return;
        case 0x21B: out += 't'; return;
        default: break;
    }
    if (c >= 0xC0 && c <= 0xFF) { out += kLatin1[c - 0xC0]; return; }
    if (c >= 0x100 && c <= 0x17F) { out += kLatinExtA[c - 0x100]; return; }
    out += '?';
}

// Raw text -> ASCII; every line ending becomes '\n'.
std::string toAscii(const uint8_t* s, size_t n)
{
    std::string out;
    out.reserve(n);
    size_t i = 0;
    while (i < n)
    {
        uint32_t c;
        const uint8_t b = s[i];
        if (b == '\r') { c = '\n'; i += (i + 1 < n && s[i + 1] == '\n') ? 2 : 1; }
        else if (b < 0x80) { c = b; ++i; }
        else
        {
            const int len = (b >= 0xC2 && b <= 0xDF) ? 2 : (b >= 0xE0 && b <= 0xEF) ? 3 : (b >= 0xF0 && b <= 0xF4) ? 4 : 0;
            bool ok = len != 0 && i + (size_t)len <= n;
            for (int k = 1; ok && k < len; ++k) if ((s[i + (size_t)k] & 0xC0) != 0x80) ok = false;
            if (ok)
            {
                c = len == 2 ? (b & 0x1Fu) : len == 3 ? (b & 0x0Fu) : (b & 0x07u);
                for (int k = 1; k < len; ++k) c = (c << 6) | (s[i + (size_t)k] & 0x3Fu);
                i += (size_t)len;
            }
            else
            {
                c = b < 0xA0 ? kCp1252[b - 0x80] : b;
                if (c == 0) c = '?';
                ++i;
            }
        }
        if (c == '\n') out += '\n';
        else appendFolded(out, c);
    }
    return out;
}

std::string toAscii(const std::string& s) { return toAscii(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

bool endsWithTxt(const std::string& name)
{
    if (name.size() < 5) return false;
    std::string ext = name.substr(name.size() - 4);
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    return ext == ".txt";
}

// File name as shown on screen: no ".txt", ASCII, at most kLineWidth characters.
std::string displayName(const std::string& file)
{
    std::string s = toAscii(endsWithTxt(file) ? file.substr(0, file.size() - 4) : file);
    for (char& c : s) if (c == '\n') c = ' ';
    if (s.size() > (size_t)kLineWidth) s.resize((size_t)kLineWidth);
    return s;
}

// Word wrap at kLineWidth. Sets `truncated` when the text has more than kMaxDocLines lines.
std::vector<std::string> wrapText(const std::string& text, bool& truncated)
{
    std::vector<std::string> lines;
    truncated = false;
    size_t p = 0;
    while (true)
    {
        size_t e = text.find('\n', p);
        std::string line = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (line.empty()) lines.emplace_back();
        size_t q = 0;
        while (q < line.size())
        {
            if ((int)lines.size() >= kMaxDocLines) break;
            size_t rest = line.size() - q;
            if (rest <= (size_t)kLineWidth) { lines.push_back(line.substr(q)); break; }
            size_t cut = (size_t)kLineWidth;                 // line[q + kLineWidth] exists here
            while (cut > 0 && line[q + cut] != ' ') --cut;
            if (cut == 0) cut = (size_t)kLineWidth;          // one long word: hard break
            size_t take = cut;
            while (take > 0 && line[q + take - 1] == ' ') --take;
            lines.push_back(line.substr(q, take));
            q += cut;
            while (q < line.size() && line[q] == ' ') ++q;
        }
        if ((int)lines.size() >= kMaxDocLines)
        {
            bool more = (e != std::string::npos) || q < line.size();
            if ((int)lines.size() > kMaxDocLines) lines.resize((size_t)kMaxDocLines);
            if (more) { truncated = true; lines.back() = "... (rest of file not shown)"; }
            break;
        }
        if (e == std::string::npos) break;
        p = e + 1;
    }
    return lines;
}

int compareNoCase(const std::string& a, const std::string& b)
{
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i)
    {
        int x = std::tolower((unsigned char)a[i]), y = std::tolower((unsigned char)b[i]);
        if (x != y) return x - y;
    }
    return (int)a.size() - (int)b.size();
}

struct FileEntry
{
    std::string name;    // file name on disk, e.g. "Song.txt"
    std::string shown;   // name on screen
    std::string path;
    bool operator==(const FileEntry& o) const { return name == o.name && path == o.path; }
};

long long nowMs()
{
    using namespace std::chrono;
    return (long long)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

class LyricsViewer : public mpc::Plugin
{
public:
    LyricsViewer() : mpc::Plugin(makeInfo())
    {
        addParam(mpc::choiceParam("font", "Font", { "Small", "Medium", "Large" }, 0));
        addParam(mpc::intParam("file", "File", 1, kMaxFiles, 1));
        addParam(mpc::intParam("scroll", "Scroll", 1, kScrollSteps, 1));
        addDisplayParam("title", "Title");
        addDisplayParam("status", "Status");
        char id[16], name[16];
        for (int i = 1; i <= kNumLines; ++i)
        {
            std::snprintf(id, sizeof id, "line%02d", i);
            std::snprintf(name, sizeof name, "Line %d", i);
            addDisplayParam(id, name);
        }
        for (int i = 1; i <= kNumRows; ++i)
        {
            std::snprintf(id, sizeof id, "row%02d", i);
            std::snprintf(name, sizeof name, "Row %d", i);
            addDisplayParam(id, name);
        }

        findFolders();
        files_ = scanFiles();
        lastScanMs_ = nowMs();
        setMessage();
        lastFont_ = getInt(P_FONT);
        lastScroll_ = getInt(P_SCROLL);

        running_ = true;
        worker_ = std::thread([this] { workerLoop(); });
    }

    ~LyricsViewer() override
    {
        {
            std::lock_guard<std::mutex> lk(wakeMu_);
            running_ = false;
        }
        wakeCv_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    // Audio passes through. Inputs and outputs are usually the same buffers.
    void process(mpc::ProcessContext& ctx) override
    {
        const int ch = std::min(ctx.numInputs, ctx.numOutputs);
        for (int c = 0; c < ch; ++c)
        {
            const float* in = ctx.inputs ? ctx.inputs[c] : nullptr;
            float* out = ctx.outputs[c];
            if (in != nullptr && out != nullptr && in != out)
                std::memmove(out, in, sizeof(float) * (size_t)ctx.numFrames);
        }
    }

    // Any thread. Counts File changes made by the user (Q-Link, FILES page), not by this plugin.
    void parameterChanged(int index, float plainValue) override
    {
        (void)plainValue;
        if (index == P_FILE && !selfSet_.load()) fileTouchSeq_.fetch_add(1);
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        (void)plain;
        if (index == P_FONT || index == P_FILE) return false;
        std::lock_guard<std::mutex> lk(dataMu_);
        const int font = mpc::clamp(getInt(P_FONT), 0, 2);
        const int vis = kVisible[font];
        const int top = topLine(font);
        const int total = (int)doc_.size();
        out.clear();
        if (index == P_SCROLL)
        {
            out = std::to_string(top + 1);
        }
        else if (index == P_TITLE)
        {
            if (state_ == State::Missing) out = "Not found";
            else if (state_ != State::None) out = displayName(openName_);
            else out = files_.empty() ? "No files" : "-";
        }
        else if (index == P_STATUS)
        {
            if (state_ == State::Ok)
            {
                char buf[48];
                std::snprintf(buf, sizeof buf, "%d-%d of %d", top + 1, std::min(top + vis, total), total);
                out = buf;
            }
        }
        else if (index >= P_LINE0 && index < P_LINE0 + kNumLines)
        {
            const int k = index - P_LINE0;
            if (k < vis && top + k < total) out = doc_[(size_t)(top + k)];
        }
        else if (index >= P_ROW0 && index < P_COUNT)
        {
            const int r = index - P_ROW0;
            const int sel = mpc::clamp(getInt(P_FILE) - 1, 0, kMaxFiles - 1);
            const int idx = (sel / kNumRows) * kNumRows + r;
            if (idx < (int)files_.size()) out = files_[(size_t)idx].shown;
            else if (files_.empty() && r == 0) out = "No files";
        }
        return true;
    }

    // Project state: the open file's name ("LYV2" + name). Font and scroll are parameters.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        std::lock_guard<std::mutex> lk(dataMu_);
        out.assign({ 'L', 'Y', 'V', '2' });
        out.insert(out.end(), openName_.begin(), openName_.end());
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        std::string name;
        if (size >= 4 && std::memcmp(data, "LYV2", 4) == 0)
            name.assign(reinterpret_cast<const char*>(data + 4), size - 4);
        else if (size >= 4 && std::memcmp(data, "LYV1", 4) == 0)
            name = nameFromV1(data, size);
        else
            return;
        if (name.find('\0') != std::string::npos) name.resize(name.find('\0'));
        {
            std::lock_guard<std::mutex> lk(dataMu_);
            restoreName_ = name;
        }
        stateLoaded_.store(true);
        wakeCv_.notify_all();
    }

private:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Lyrics";           // short: the MPC's effects rack shortens wide names ("Lyrics.iewer")
        i.vendor = "GeorgeRain";
        i.uniqueId = MPC_FOURCC('G', 'f', '3', 'L');
        i.version = 1102;            // 1.1.2
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.tailSamples = 1;
        return i;
    }

    void addDisplayParam(const char* id, const char* name)
    {
        mpc::Param p = mpc::floatParam(id, name, 0.0f, 1.0f, 0.0f);
        p.automatable = false;
        addParam(p);
    }

    // Version 1.0 stored the file name after "LYV1"; pick out the "....txt" text.
    static std::string nameFromV1(const uint8_t* d, size_t n)
    {
        for (size_t i = 4; i + 4 <= n; ++i)
        {
            if (d[i] == '.' && (d[i + 1] | 32) == 't' && (d[i + 2] | 32) == 'x' && (d[i + 3] | 32) == 't')
            {
                size_t s = i;
                while (s > 4 && d[s - 1] >= 0x20 && d[s - 1] != '/' && d[s - 1] != 0x7F) --s;
                return std::string(reinterpret_cast<const char*>(d + s), i + 4 - s);
            }
        }
        return std::string();
    }

    // ----- folders and files (worker thread, and once in the constructor) --------------

    void findFolders()
    {
        folders_.clear();
        const std::string base = mpc::pluginFolder();
        if (base.empty()) return;
        // <drive>/Lyrics: the drive is above the "VST2 Plugins" folder.
        std::string a = base;
        for (int level = 0; level < 3; ++level)
        {
            std::string up = mpc::detail::parentOf(a);
            if (up.empty() || up == a) break;
            a = up;
            addFolder((a == "/" ? std::string() : a) + "/Lyrics");
        }
        addFolder(base + "/Content/Lyrics");
    }

    void addFolder(const std::string& f)
    {
        if (std::find(folders_.begin(), folders_.end(), f) == folders_.end()) folders_.push_back(f);
    }

    std::vector<FileEntry> scanFiles() const
    {
        std::vector<FileEntry> list;
        for (const std::string& folder : folders_)
        {
            DIR* dir = opendir(folder.c_str());
            if (dir == nullptr) continue;
            while (dirent* de = readdir(dir))
            {
                std::string nm = de->d_name;
                if (nm.empty() || nm[0] == '.' || !endsWithTxt(nm) || list.size() >= 2 * (size_t)kMaxFiles) continue;
                bool dup = false;
                for (const FileEntry& f : list) if (f.name == nm) { dup = true; break; }
                if (dup) continue;
                FileEntry e;
                e.name = nm;
                e.path = folder + "/" + nm;
                struct stat st;
                if (stat(e.path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
                e.shown = displayName(nm);
                list.push_back(e);
            }
            closedir(dir);
        }
        std::sort(list.begin(), list.end(), [](const FileEntry& a, const FileEntry& b) {
            int c = compareNoCase(a.shown, b.shown);
            return c != 0 ? c < 0 : a.name < b.name;
        });
        if (list.size() > (size_t)kMaxFiles) list.resize((size_t)kMaxFiles);
        return list;
    }

    int findFile(const std::string& name) const   // call locked
    {
        if (name.empty()) return -1;
        for (size_t i = 0; i < files_.size(); ++i) if (files_[i].name == name) return (int)i;
        return -1;
    }

    // Text shown when no file content is shown. Call locked.
    void setMessage()
    {
        std::string text;
        switch (state_)
        {
            case State::Missing:
                text = "File not found:\n" + displayName(openName_) +
                       "\n\nIt was open in this project but is no longer in the Lyrics folder.";
                break;
            case State::Unreadable: text = "Could not read this file."; break;
            case State::Empty: text = "(This file is empty.)"; break;
            default:
                text = files_.empty()
                    ? "No text files found.\n\nCopy .txt files into a folder called Lyrics at the top of your drive "
                      "(next to the VST2 Plugins folder), or into Content/Lyrics inside the plugin folder.\n\n"
                      "New files show up within a few seconds."
                    : "Pick a file on the FILES page.";
                break;
        }
        bool truncated = false;
        doc_ = wrapText(text, truncated);
    }

    static State loadFile(const std::string& path, std::vector<std::string>& lines)
    {
        std::vector<uint8_t> bytes;
        if (!mpc::readFile(path, bytes)) return State::Unreadable;
        if (bytes.size() > kMaxFileBytes) bytes.resize(kMaxFileBytes);
        bool truncated = false;
        lines = wrapText(toAscii(bytes.data(), bytes.size()), truncated);
        if (!truncated) while (!lines.empty() && lines.back().empty()) lines.pop_back();
        for (const std::string& l : lines)
            if (l.find_first_not_of(' ') != std::string::npos) return State::Ok;
        return State::Empty;
    }

    int topLine(int font) const   // call locked
    {
        const int vis = kVisible[font];
        const int maxTop = std::max(0, (int)doc_.size() - vis);
        return std::min(mpc::clamp(getInt(P_SCROLL) - 1, 0, kScrollSteps - 1), maxTop);
    }

    // ----- background work ----------------------------------------------------------

    void workerLoop()
    {
        std::unique_lock<std::mutex> lk(wakeMu_);
        while (running_)
        {
            lk.unlock();
            step();
            lk.lock();
            wakeCv_.wait_for(lk, std::chrono::milliseconds(50), [this] { return !running_; });
        }
    }

    // Sets a parameter from the worker and tells the MPC, without counting it as a user pick.
    void setOwn(int index, float plain)
    {
        selfSet_.store(true);
        set(index, plain);
        selfSet_.store(false);
        notifyHostParameterChanged(index);
    }

    // Opens `name` (or shows "not found"). keepScroll: restoring a project, not a new pick.
    void openFile(const std::string& name, bool keepScroll, bool& redraw)
    {
        std::string path;
        int idx;
        {
            std::lock_guard<std::mutex> lk(dataMu_);
            idx = findFile(name);
            if (idx >= 0) path = files_[(size_t)idx].path;
        }
        std::vector<std::string> lines;
        State st = idx >= 0 ? loadFile(path, lines) : State::Missing;
        {
            std::lock_guard<std::mutex> lk(dataMu_);
            openName_ = name;
            state_ = st;
            if (st == State::Ok) doc_.swap(lines);
            else setMessage();
        }
        if (idx >= 0 && getInt(P_FILE) - 1 != idx) setOwn(P_FILE, (float)(idx + 1));
        if (!keepScroll && getInt(P_SCROLL) != 1) setOwn(P_SCROLL, 1.0f);
        redraw = true;
    }

    void step()
    {
        bool redraw = false;
        const long long now = nowMs();

        // 1. Re-read the folders every couple of seconds.
        if (now - lastScanMs_ >= kRescanMs)
        {
            lastScanMs_ = now;
            std::vector<FileEntry> list = scanFiles();
            std::string reopen;
            int moved = -1;
            {
                std::lock_guard<std::mutex> lk(dataMu_);
                if (!(list == files_))
                {
                    files_.swap(list);
                    redraw = true;
                    const int idx = findFile(openName_);
                    if (state_ == State::Missing && idx >= 0) reopen = openName_;     // the file is back
                    else if (state_ == State::None) setMessage();
                    if (idx >= 0 && state_ != State::Missing) moved = idx;
                }
            }
            if (!reopen.empty()) openFile(reopen, true, redraw);
            else if (moved >= 0 && getInt(P_FILE) - 1 != moved)
                setOwn(P_FILE, (float)(moved + 1));    // keep the File value on the open file
        }

        // 2. A project or preset was loaded: open its file, keep its scroll position.
        if (stateLoaded_.exchange(false))
        {
            std::string name;
            {
                std::lock_guard<std::mutex> lk(dataMu_);
                name = restoreName_;
            }
            pickSince_ = 0;
            lastSeq_ = fileTouchSeq_.load();         // the load's own File write is not a pick
            if (!name.empty()) openFile(name, true, redraw);
            else
            {
                std::lock_guard<std::mutex> lk(dataMu_);
                openName_.clear();
                state_ = State::None;
                setMessage();
                redraw = true;
            }
        }

        // 3. The user changed File (Q-Link, FILES page): open that file once it settles.
        const int seq = fileTouchSeq_.load();
        if (seq != lastSeq_)
        {
            if (pickSince_ == 0 || seq != pickSeq_) { pickSince_ = now; pickSeq_ = seq; }
            else if (now - pickSince_ >= kPickSettleMs)
            {
                pickSince_ = 0;
                lastSeq_ = seq;
                const int file = getInt(P_FILE) - 1;
                std::string name;
                bool open = false;
                {
                    std::lock_guard<std::mutex> lk(dataMu_);
                    if (file >= 0 && file < (int)files_.size())
                    {
                        name = files_[(size_t)file].name;
                        open = name != openName_ || state_ != State::Ok;
                    }
                }
                if (open) openFile(name, false, redraw);
                else redraw = true;
            }
        }

        // 4. Font or scroll moved: redraw.
        const int font = getInt(P_FONT), scroll = getInt(P_SCROLL);
        if (font != lastFont_ || scroll != lastScroll_) { lastFont_ = font; lastScroll_ = scroll; redraw = true; }

        if (redraw) requestDisplayUpdate();
    }

    // Shared between threads (guarded by dataMu_).
    std::mutex dataMu_;
    std::vector<FileEntry> files_;
    std::vector<std::string> doc_;
    std::string openName_;
    std::string restoreName_;
    State state_ = State::None;

    // Worker thread only (after construction).
    std::vector<std::string> folders_;
    long long lastScanMs_ = 0;
    int lastFont_ = 0, lastScroll_ = 1;
    long long pickSince_ = 0;
    int lastSeq_ = 0, pickSeq_ = 0;

    std::atomic<int> fileTouchSeq_{ 0 };
    std::atomic<bool> selfSet_{ false };
    std::atomic<bool> stateLoaded_{ false };
    std::mutex wakeMu_;
    std::condition_variable wakeCv_;
    bool running_ = false;
    std::thread worker_;
};

MPC_PLUGIN_ENTRY(LyricsViewer)
