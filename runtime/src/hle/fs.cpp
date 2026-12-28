// coreinit FS and nn_save: map Wii U volume paths onto host directories.
//   /vol/content/...  -> <game>/content/...
//   /vol/code/...     -> <game>/code/...
//   /vol/meta/...     -> <game>/meta/...
//   /vol/save/...     -> <save dir>/...
#ifdef PMCS_CNFP01
#include "../pmcs_boot.h"
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#endif
#include <condition_variable>
#include <deque>
#include <vector>
#include "../pmcs_stage.h"
#include <string>
void pmcs_warm_maps(const std::string&);
#endif
#include "../mods/game_archive_copies.h"
#include "../mods/story_mail.h"
#include "../mods/actor_model_cache.h"
#include "../mods/game_layouts.h"
#include "../mods/link_masks.h"
#include "../mods/link_poses.h"
#include "../mods/player_models.h"
#include "../mods/achievements_host.h"
#include "../mods/item_icons.h"
#include "../mods/story_lyt_screen.h"
#include "../mods/story_store.h"
#include "../mods/save_folder_writes.h"
#include "../platform/filesystem.h"

#include <atomic>
#include <cstdio>
#ifndef _WIN32
#include <strings.h>
#endif
#include <chrono>
#include <mutex>
#include <thread>
#include <string>
#include <unordered_map>

#include "../runtime.h"
#include "../write_watch.h"
#include "../mods/content.h"
#include "../mods/text_merge.h"
#include "../mods/mod_stages_files.h"
#include "../game_languages.h"
#include "../randomizer_identity.h"
#include <filesystem>
#include "../rtl_text.h"
#include "save_root.h"
#include "os_time.h"
#include "picto_quest.h"

namespace hle_fs {
namespace {
std::mutex g_save_root_mutex;
std::string g_save_root;
std::atomic<bool> g_save_root_set{false};  // an override is set (the world editor's test mode): only then the lock
}  // namespace
void set_save_root(const std::string& dir) {
    std::lock_guard<std::mutex> lk(g_save_root_mutex);
    g_save_root = dir;
    g_save_root_set.store(!dir.empty(), std::memory_order_release);
}
std::string save_root() {
    if (!g_save_root_set.load(std::memory_order_acquire)) return config::save_dir;
    std::lock_guard<std::mutex> lk(g_save_root_mutex);
    return g_save_root.empty() ? config::save_dir : g_save_root;
}
}  // namespace hle_fs

namespace {

enum FSStatus : int32_t {
    FS_OK = 0,
    FS_END = -2,
    FS_EXISTS = -5,
    FS_NOT_FOUND = -6,
    FS_NOT_FILE = -7,
    FS_NOT_DIR = -8,
    FS_ACCESS_ERROR = -10,
};

struct OpenFile {
    FILE* f;
    std::string path;  // guest path
    std::string mode;
    uint64_t limit = UINT64_MAX;  // the game's part of a save file with the story block (story_store.h)
    bool story = false;           // a save file that carries the story block
    std::string host;
    std::string final_host;       // written through `host`, a temporary file renamed over this one when closed
    bool failed = false;          // a write failed: the temporary file never replaces final_host
};
struct OpenDir {
    DIR* d;
    std::string path;  // host path
    std::string gpath;
    uint32_t read = 0;  // entries returned so far
};

bool trace_story() {
    static const bool on = [] { const char* e = getenv("PMCS_STORY_STORE_TRACE"); return e && *e == '1'; }();
    return on;
}

std::mutex g_fs_mutex;
std::unordered_map<uint32_t, OpenFile> g_files;
std::unordered_map<uint32_t, OpenDir> g_dirs;
uint32_t g_next_handle = 1;

std::string host_path_exact(const std::string& guest) {
    std::string p = guest;
    auto map = [&](const char* prefix, const std::string& root) -> bool {
        size_t n = strlen(prefix);
        if (p.compare(0, n, prefix) == 0) {
            p = root + p.substr(n);
            return true;
        }
        return false;
    };
    if (map("/vol/content", config::game_dir + "/content")) return p;
    if (map("/vol/code", config::game_dir + "/code")) return p;
    if (map("/vol/meta", config::game_dir + "/meta")) return p;
    if (map("/vol/save", hle_fs::save_root())) return p;
    if (!p.empty() && p[0] != '/') return config::game_dir + "/content/" + p;  // relative to cwd (/vol/content)
    return config::game_dir + p;
}

#ifndef _WIN32
// Wii U volumes are case-insensitive (the game asks for Common/Audiores, the disc folder is AudioRes);
// case-sensitive host file systems (Linux, case-sensitive APFS) need the path resolved one component
// at a time. Exact matches cost one stat(); resolved directories are cached. Components that don't
// exist yet (new save files) keep the guest's spelling.
std::string resolve_case(const std::string& p) {
    struct stat st;
    if (stat(p.c_str(), &st) == 0) return p;
    static std::mutex mu;
    static std::unordered_map<std::string, std::string> dirs;  // lower-cased dir path -> host dir path
    std::lock_guard<std::mutex> lk(mu);
    auto lower = [](std::string s) { for (char& ch : s) ch = (char)tolower((unsigned char)ch); return s; };
    std::string cur = p.compare(0, 1, "/") == 0 ? "/" : "";
    size_t pos = cur.size();
    while (pos <= p.size()) {
        size_t e = p.find('/', pos);
        if (e == std::string::npos) e = p.size();
        std::string comp = p.substr(pos, e - pos);
        pos = e + 1;
        if (comp.empty()) { if (e == p.size()) break; continue; }
        std::string base = cur.empty() ? "" : (cur == "/" ? "/" : cur + "/");
        std::string cand = base + comp;
        std::string key = lower(cand);
        if (auto it = dirs.find(key); it != dirs.end()) { cur = it->second; continue; }
        if (stat(cand.c_str(), &st) != 0) {
            std::string found;
            if (DIR* d = opendir(cur.empty() ? "." : cur.c_str())) {
                while (dirent* de = readdir(d))
                    if (!strcasecmp(de->d_name, comp.c_str())) { found = de->d_name; break; }
                closedir(d);
            }
            if (found.empty()) return cand + (e < p.size() ? p.substr(e) : "");  // not there: keep the rest as asked
            cand = base + found;
        }
        if (e < p.size()) dirs[key] = cand;  // only directories are cached
        cur = cand;
    }
    return cur;
}
#endif

std::string host_path(const std::string& guest) {
    constexpr std::string_view sci = "/vol/storage_mlc01/sys/title/0005001b/1005c000/content";
    if (guest == sci || guest == std::string(sci)+"/language.txt") {
#if defined(__ANDROID__) && defined(PMCS_CNFP01)
        // Setup installs the ISO language table in Context.getFilesDir().
        // Both FSOpenDir and FSOpenFile must resolve to that same directory.
        const char* files = SDL_GetAndroidInternalStoragePath();
        if (!files) return {};
        const std::string dir = std::string(files) + "/sci";
        LOG("[sci] %s -> %s", guest.c_str(), dir.c_str());
#else
        const std::string dir = "runtime/assets/sci";
#endif
        return guest == sci ? dir : dir + "/language.txt";
    }
#ifdef _WIN32
    return host_path_exact(guest);  // Windows file systems are case-insensitive
#else
    return resolve_case(host_path_exact(guest));
#endif
}

// An in-app randomized game's own file (randomizer_identity.h overlay_root: only the files the randomizer
// changed) for a /vol/content, /vol/code or /vol/meta path; "" when it has none.
std::string overlay_path(const std::string& guest) {
    const std::string& root = randomizer::overlay_root();
    if (root.empty()) return {};
    const std::string g = !guest.empty() && guest[0] != '/' ? "/vol/content/" + guest : guest;
    for (const char* volume : {"/vol/content", "/vol/code", "/vol/meta"}) {
        const size_t n = strlen(volume);
        if (g.compare(0, n, volume) != 0 || (g.size() > n && g[n] != '/')) continue;
        std::string p = root + "/" + (volume + 5) + g.substr(n);
#ifndef _WIN32
        p = resolve_case(p);
#endif
        std::error_code ec;
        return std::filesystem::is_regular_file(p, ec) ? p : std::string();
    }
    return {};
}

// A content mod's 2D language pack (permanent_2d_*.pack) is merged per message over the pack the game would read
// without it (text_merge.h, #740): an in-app randomized game's (overlay_path), the active language source's, or the
// installed game's. The game also asks for the pack in another folder than Common/Pack (Cafe/JP/Pack, its "local"
// device), where only the content mod has it; the base is then the Common/Pack file of the same name.
std::string merged_language_pack(const std::string& guest, const std::string& mod_pack) {
    const size_t slash = guest.find_last_of('/');
    const std::string file = slash == std::string::npos ? guest : guest.substr(slash + 1);
    if (mods::content::pack_language(file).empty()) return mod_pack;
    const std::string common = "/vol/content/Common/Pack/" + file;
    std::error_code ec;
    auto exists = [&](const std::string& p) { return !p.empty() && std::filesystem::is_regular_file(p, ec); };
    std::string original = game_lang::redirect(guest);
    if (!exists(original)) original = game_lang::redirect(common);
    if (!exists(original)) original = host_path(common);
    if (!exists(original)) original.clear();
    std::string base = overlay_path(common);
    if (!exists(base)) base = original;
    return mods::text_merge::pack_for(mod_pack, base, original);
}

// Optional content mods affect read-only content access only. A content mod's file comes first, then
// an in-app randomized game's changed file (overlay_path), then the pack of the active language source (game_languages.h: the European or Japanese pack the player
// chose, read under the name the game asks for), then the installed game.
std::string read_path(const std::string& guest,const std::string& mode="rb") {
    if (guest.starts_with("/vol/save/")) return host_path(guest);
    if(const char* trace=std::getenv("PMCS_MOD_ACTOR_HEAPS");trace&&std::string(trace)=="1"&&guest.find("/mod")!=std::string::npos)LOG("[mod_actor_fs] %s mode=%s override=%s",guest.c_str(),mode.c_str(),actor_model_cache::archive_for(guest).c_str());
    if(mode=="r"||mode=="rb")if(auto model=actor_model_cache::archive_for(guest);!model.empty())return model;
    if(mode=="r"||mode=="rb")if(auto copy=game_archive_copies::path_for(guest);!copy.empty())return copy;  // a game archive's renamed copy (game_archive_copies.h)
    if(mode=="r"||mode=="rb")if(auto model=story_mail::model_override(guest);!model.empty())return model;  // the story notebook's model
    if(mode=="r"||mode=="rb")if(auto lyt=story_lyt_screen::archive_for(guest);!lyt.empty())return lyt;  // a story layout (story_lyt_screen.h)
    if(mode=="r"||mode=="rb")if(auto stage=mod_stages::archive_for(guest);!stage.empty())return stage;  // a mod stage (mod_stages.h)
    auto override=mods::content::replacement(guest,mode);
    if(!override.empty())override=merged_language_pack(guest,override);  // a text mod over the seed's or game's text (#740)
    if(override.empty()&&(mode=="r"||mode=="rb"))override=overlay_path(guest);
    if(!override.empty())if(const char* trace=std::getenv("PMCS_TEST_CONTENT_TRACE");trace&&std::string(trace)=="1")LOG("[content-mod] read %s -> %s",guest.c_str(),override.c_str());
    if(override.empty()&&(mode=="r"||mode=="rb"))override=game_lang::redirect(guest);
    const std::string path=override.empty()?host_path(guest):override;
    if(mode=="r"||mode=="rb")game_layouts::note_open(guest,path);  // the game's layout art for mods (game_layouts.h)
    if(mode=="r"||mode=="rb")link_poses::note_open(guest,path);    // Link's model for the touch buttons' poses (link_poses.h)
    if(mode=="r"||mode=="rb")player_models::note_open(guest,path);  // the pack whose Link a player model goes over (player_models.h)
    if(mode=="r"||mode=="rb")link_masks::note_open(guest,path);    // Link's colour masks, made from his textures (link_masks.h)
    if(mode=="r"||mode=="rb")achievements::note_open(guest,path);  // the item fanfare for the Achievements pop-up (achievements_host.h)
    // the 2D language pack with the mod items' icons (item_icons.h), built from the file the game would read
    if(mode=="r"||mode=="rb")if(auto icons=item_icons::pack_for(guest,path);!icons.empty())return icons;
    return path;
}

void make_parent_dirs(const std::string& path) {
    std::error_code ec; std::filesystem::create_directories(std::filesystem::path(path).parent_path(),ec);
}

void fill_stat(uint32_t out, const struct stat& st, uint64_t size = UINT64_MAX) {
    memset(mem::ptr(out), 0, 0x64);
    bool dir = S_ISDIR(st.st_mode);
    if (size == UINT64_MAX) size = (uint64_t)st.st_size;
    st32(out + 0x00, dir ? 0x80000000u : 0x01000000u);
    st32(out + 0x04, 0x666);
    st32(out + 0x10, dir ? 0 : (uint32_t)size);
    st32(out + 0x14, dir ? 0 : (uint32_t)size);
}
// Quest Logs that earlier builds stamped with the time since the start instead of the date (#322,
// os_time.h) get the file's last-modified time as their date when the game reads them, and
// converted GameCube files stuck in Lenzo's Picto Box test get the Deluxe Picto Box (#306,
// picto_quest.h); the game writes the result back with its next save.
void repair_save_stamps(FILE* f, uint64_t start, uint32_t dst, size_t n) {
    struct stat st;
    if (fstat(fileno(f), &st) != 0) return;
    const int64_t stamp = os_time::from_unix((int64_t)st.st_mtime);
    for (uint32_t k = 0; k < 3; k++) {
        const uint64_t block = (uint64_t)k * os_time::kSaveBlock;
        if (block < start || block + os_time::kSaveBlock > start + n) continue;
        uint8_t* data = mem::ptr(dst + (uint32_t)(block - start));
        if (os_time::repair_save_stamp(data, stamp))
            LOG("[save] Quest Log %u had no save date (earlier builds): using the file's date", k + 1);
        // a GameCube file converted while Lenzo waited for the Forest Firefly (#306, picto_quest.h)
        if (picto_quest::repair(data))
            LOG("[save] Quest Log %u (converted GameCube save): Lenzo's test passed without the Deluxe Picto Box, "
                "given now as in HD", k + 1);
    }
}

// the size the game sees: a save file's story block is not part of it
uint64_t game_size(const std::string& gpath, const std::string& hp, const struct stat& st) {
    return !S_ISDIR(st.st_mode) && story_store::is_save_file(gpath) ? story_store::game_size(hp, (uint64_t)st.st_size)
                                                                      : (uint64_t)st.st_size;
}

#ifdef PMCS_CNFP01
// data00.bin is opened for a complete replacement. Keep the guest bytes
// private until close. Only the worker touches the temporary file.
struct SaveImage {
    std::string path;
    std::vector<uint8_t> bytes;
    size_t pos=0;
    bool failed=false;
};
std::unordered_map<uint32_t,SaveImage> staged;
std::mutex commitLock;
std::condition_variable saveReady;
std::deque<SaveImage> pendingSaves;
bool saving=false;
bool saveError=false;

bool commit_save(SaveImage image) {
    const auto& path=image.path;
    make_parent_dirs(path);
    if (!save_folder::prepare_written(path,false)) return false;
    FILE* out=fopen((path+".wwhd-part").c_str(),"wb");
    bool ok=out && fwrite(image.bytes.data(),1,image.bytes.size(),out)==image.bytes.size()
                && host::flush_file(out);
    if (out && fclose(out)!=0) ok=false;
    if (!ok) { save_folder::discard_written(path); return false; }
    if (!save_folder::commit_written(path)) return false;
    LOG("[save] data00.bin committed (%zu bytes)",image.bytes.size());
    return true;
}
bool drain_save() {
    std::unique_lock lock(commitLock);
    saveReady.wait(lock,[]{ return !saving && pendingSaves.empty(); });
    return !saveError;
}

struct SaveWorker {
    bool stopping=false;
    std::thread thread;
    SaveWorker():thread([this] {
        std::unique_lock lock(commitLock);
        for (;;) {
            saveReady.wait(lock,[this]{ return stopping || !pendingSaves.empty(); });
            if (pendingSaves.empty()) break;
            auto image=std::move(pendingSaves.front());
            pendingSaves.pop_front();
            saving=true;
            lock.unlock();
            bool ok=false;
            try { ok=commit_save(std::move(image)); } catch (...) {}
            if (!ok) LOG("[save] ERROR: data00.bin could not be committed");
            lock.lock();
            saveError=!ok;
            saving=false;
            saveReady.notify_all();
        }
    }) {}
    ~SaveWorker() {
        { std::lock_guard lock(commitLock); stopping=true; }
        saveReady.notify_all();
        thread.join();
    }
};
bool submit_save(SaveImage image) {
    if (image.failed || image.bytes.empty()) return false;
    try {
        static SaveWorker worker;
        std::lock_guard lock(commitLock);
        pendingSaves.push_back(std::move(image));
        saveReady.notify_all();
        return true;
    } catch (...) { return false; }
}
#endif

int32_t open_file(const std::string& gpath, const std::string& mode, uint32_t out_handle) {
    if (mode.find_first_of("wa+") != std::string::npos && !gpath.starts_with("/vol/save/"))
        return FS_ACCESS_ERROR;
#ifdef PMCS_CNFP01
    if (gpath=="/vol/save/user/data00.bin") {
        if (mode=="w" || mode=="wb") {
            std::lock_guard lock(g_fs_mutex);
            const auto h=g_next_handle++;
            staged.emplace(h,SaveImage{read_path(gpath,mode)});
            st32(out_handle,h);
            return FS_OK;
        }
        if (!drain_save()) return FS_ACCESS_ERROR;
    }
#endif
    std::string hp = read_path(gpath,mode);
    if (mode.find_first_of("wa") != std::string::npos) make_parent_dirs(hp);
    std::string m = mode;
    if (m.find('b') == std::string::npos) m += "b";
    // a chosen save folder (save_folder.h, often a cloud folder): the game writes a temporary file,
    // renamed over the save when it is closed, so a cloud app never uploads half a save
    std::string final_host;
    if ((save_folder::writes_through_temporary() || gpath.starts_with("/vol/save/user/")) && mode.find_first_of("wa+") != std::string::npos && gpath.rfind("/vol/save/", 0) == 0) {
        final_host = hp;
        hp += ".wwhd-part";
        // updates and appends start from the save's contents; a failed copy fails the open
        if (!save_folder::prepare_written(final_host, mode[0] != 'w')) return FS_ACCESS_ERROR;
    }
    FILE* f = fopen(hp.c_str(), m.c_str());
#ifdef PMCS_CNFP01
    if (f && gpath.starts_with("/vol/content/arc/") && gpath.ends_with(".lzarc")) {
        pmcs_warm_maps(hp);
    }
#endif
    if (f && gpath.starts_with("/vol/content/arc/Fld_") && gpath.ends_with("_map.lzarc")) {
        const auto stage=gpath.substr(21,gpath.size()-21-10);
#ifdef PMCS_CNFP01
        pmcs::field_loaded(stage);
#endif
        LOG("[Level] Ladezone %s",stage.c_str());
    }
    if (f && gpath=="/vol/content/arc/COMMON_WORLDMAP.lzarc") {
#ifdef PMCS_CNFP01
        pmcs::field_loaded({});
#endif
        LOG("[Level] Weltkarte wird geladen");
    }
    TRACE("[fs] open %s (%s) -> %s", gpath.c_str(), mode.c_str(), f ? "ok" : "not found");
    if (gpath.ends_with("/data00.bin"))
        LOG("[save] %s %s -> %s (%s)", mode.c_str(), gpath.c_str(), (final_host.empty()?hp:final_host).c_str(), f?"ok":"open failed");
    if (!f) return FS_NOT_FOUND;
    const bool story = story_store::is_save_file(gpath);
    uint64_t limit = UINT64_MAX;
    if (story && mode.find_first_of("wa") == std::string::npos) limit = story_store::opened_for_read(gpath, hp);
    if (story && trace_story()) LOG("[story] the game opens %s (%s)", gpath.c_str(), mode.c_str());
    if (mode.find_first_of("wa+") == std::string::npos) {
        const size_t slash = gpath.find_last_of('/');
        if (!mods::content::pack_language(slash == std::string::npos ? gpath : gpath.substr(slash + 1)).empty())
            rtl_text::language_pack_opened(hp);  // right-to-left text for an Arabic or Hebrew pack
    }
    std::lock_guard<std::mutex> lk(g_fs_mutex);
    uint32_t h = g_next_handle++;
    g_files[h] = {f, gpath, m, limit, story, hp, final_host};
    st32(out_handle, h);
    return FS_OK;
}

FILE* file(uint32_t h) {
    std::lock_guard<std::mutex> lk(g_fs_mutex);
    auto it = g_files.find(h);
    return it == g_files.end() ? nullptr : it->second.f;
}

int32_t stat_path(const std::string& gpath, uint32_t out) {
#ifdef PMCS_CNFP01
    if (gpath=="/vol/save/user/data00.bin" && !drain_save()) return FS_ACCESS_ERROR;
#endif
    struct stat st;
    const std::string hp = read_path(gpath);
    if (stat(hp.c_str(), &st) != 0) return FS_NOT_FOUND;
    fill_stat(out, st, game_size(gpath, hp, st));
    return FS_OK;
}

int32_t open_dir(const std::string& gpath, uint32_t out_handle) {
    DIR* d = opendir(host_path(gpath).c_str());
    TRACE("[fs] opendir %s -> %s", gpath.c_str(), d ? "ok" : "not found");
    if (!d) return FS_NOT_FOUND;
    std::lock_guard<std::mutex> lk(g_fs_mutex);
    uint32_t h = g_next_handle++;
    g_dirs[h] = {d, host_path(gpath), gpath};
    st32(out_handle, h);
    return FS_OK;
}

}  // namespace

// ---------------------------------------------------------------- FS
HLE(coreinit, FSInit) {}
HLE(coreinit, FSShutdown) {}
HLE(coreinit, FSAddClient) { ret(c, 0); }
HLE(coreinit, FSDelClient) { ret(c, 0); }
HLE(coreinit, FSInitCmdBlock) { memset(mem::ptr(arg(c, 0)), 0, 0xA80); }
HLE(coreinit, FSSetCmdPriority) { ret(c, 0); }
HLE(coreinit, FSSetStateChangeNotification) {}
HLE(coreinit, FSGetVolumeState) { ret(c, 1); }  // FS_VOLSTATE_READY
HLE(coreinit, FSGetLastError) { ret(c, 0); }
HLE(coreinit, FSGetLastErrorCodeForViewer) { ret(c, 0); }
HLE(coreinit, FSGetCwd) { mem::write_cstr(arg(c, 2), "/vol/content/", arg(c, 3)); ret(c, FS_OK); }

HLE(coreinit, FSOpenFile) {
    ret(c, open_file(mem::read_cstr(arg(c, 2)), mem::read_cstr(arg(c, 3)), arg(c, 4)));
}

#ifdef PMCS_CNFP01
extern "C" void pmcs_finish_saves() { drain_save(); }
#endif
HLE(coreinit, FSCloseFile) {
#ifdef PMCS_CNFP01
    {
        std::unique_lock lock(g_fs_mutex);
        if (auto node=staged.extract(arg(c,2))) {
            lock.unlock();
            ret(c,submit_save(std::move(node.mapped())) ? FS_OK : FS_ACCESS_ERROR);
            return;
        }
    }
#endif
    std::string written_guest, written_host, final_host;
    bool written = false, complete = true;
    {
        std::lock_guard<std::mutex> lk(g_fs_mutex);
        auto it = g_files.find(arg(c, 2));
        if (it != g_files.end()) {
            // a temporary file is on the disk, whole, before it can replace the save
            if (!it->second.final_host.empty()) complete = !it->second.failed && host::flush_file(it->second.f);
            if (fclose(it->second.f) != 0) complete = false;
#ifdef PMCS_CNFP01
            const auto& path = it->second.path;
            if (complete && path.starts_with("/vol/content/Graphics/UI/Title/Title.") && path.ends_with(".bfres.lz"))
                pmcs::title_loaded = true;
#endif
            written = it->second.story && it->second.mode.find_first_of("wa+") != std::string::npos;
            written_guest = it->second.path, written_host = it->second.host, final_host = it->second.final_host;
            g_files.erase(it);
        }
    }
    // a chosen save folder: the temporary file becomes the save (retried while a cloud app holds it;
    // kept for the next start if that never works), outside the lock
    if (!final_host.empty()) {
        BlockingScope b;
        if (!complete) save_folder::discard_written(final_host);
        else if (save_folder::commit_written(final_host)) written_host = final_host;
        else complete = false;
        if (!complete) written = false;  // the save is unchanged: its story block stays as it is
    }
    if (!written) written_guest.clear();
    // a save file the game wrote: the story block goes after it again (story_store.h)
    if (!written_guest.empty()) {
        BlockingScope b;
        story_store::written(written_guest, written_host);
    }
    ret(c, complete ? FS_OK : FS_ACCESS_ERROR);
}

HLE(coreinit, FSReadFile) {
    uint32_t dst = arg(c, 2), size = arg(c, 3), count = arg(c, 4);
    FILE* f = file(arg(c, 5));
    if (!f || size == 0) { ret(c, 0); return; }
    uint64_t limit = UINT64_MAX;
    bool save_file = false;
    {
        std::lock_guard<std::mutex> lk(g_fs_mutex);
        auto it = g_files.find(arg(c, 5));
        if (it != g_files.end()) limit = it->second.limit, save_file = it->second.story;
    }
    const int64_t start = save_file ? host::file_tell(f) : -1;
    if (limit != UINT64_MAX) {  // a save file's reads end at the game's part
        const int64_t pos = host::file_tell(f);
        const uint64_t left = pos < 0 || (uint64_t)pos >= limit ? 0 : limit - (uint64_t)pos;
        count = (uint32_t)std::min<uint64_t>(count, left / size);
        if (count == 0) { ret(c, 0); return; }
    }
    size_t n;
    {
        BlockingScope b;  // the calling thread waits for the disc; others on its core run
        // the kernel writes guest memory here: write-protected texture pages would fail the read
        // (EFAULT) instead of faulting into the write tracker (write_watch.h)
        wwatch::HostWrite w(dst, (uint32_t)std::min<uint64_t>((uint64_t)size * count, 0x100000000ull - dst));
        n = fread(mem::ptr(dst), 1, (size_t)size * count, f);
        // test only: PMCS_TEST_FS_MBPS=x reads at x MB/s (slow or cold storage, e.g. a phone's first
        // start; used for the ResMgr boot race, runtime/src/resmgr_sync.cpp)
        static const double mbps = getenv("PMCS_TEST_FS_MBPS") ? atof(getenv("PMCS_TEST_FS_MBPS")) : 0;
        if (mbps > 0) std::this_thread::sleep_for(std::chrono::microseconds((int64_t)(n / mbps)));
    }
    if (start >= 0) repair_save_stamps(f, (uint64_t)start, dst, n);
    ret(c, (uint32_t)(n / size));
}

HLE(coreinit, FSWriteFile) {
#ifdef PMCS_CNFP01
    {
        std::lock_guard lock(g_fs_mutex);
        if (auto it=staged.find(arg(c,5));it!=staged.end()) {
            auto& save=it->second;
            const size_t n=size_t(arg(c,3))*arg(c,4);
            if (!n) return ret(c,0);
            if (n>UINT32_MAX-save.pos) save.failed=true;
            if (!save.failed) try {
                if (save.pos+n>save.bytes.size()) save.bytes.resize(save.pos+n);
                std::memcpy(save.bytes.data()+save.pos,mem::ptr(arg(c,2)),n);
                save.pos+=n;
            } catch (...) { save.failed=true; }
            return ret(c,save.failed ? 0 : arg(c,4));
        }
    }
#endif
    uint32_t src = arg(c, 2), size = arg(c, 3), count = arg(c, 4);
    FILE* f = file(arg(c, 5));
    if (!f || size == 0) { ret(c, 0); return; }
    size_t n;
    {
        BlockingScope b;
        n = fwrite(mem::ptr(src), 1, (size_t)size * count, f);
        const bool flushed = fflush(f) == 0;
        if (n != (size_t)size * count || !flushed) {  // a full disk or an I/O error
            std::lock_guard<std::mutex> lk(g_fs_mutex);
            auto it = g_files.find(arg(c, 5));
            if (it != g_files.end()) it->second.failed = true;
        }
    }
    ret(c, (uint32_t)(n / size));
}

HLE(coreinit, FSSetPosFile) {
#ifdef PMCS_CNFP01
    {
        std::lock_guard lock(g_fs_mutex);
        if (auto it=staged.find(arg(c,2));it!=staged.end()) {
            it->second.pos=arg(c,3);
            return ret(c,FS_OK);
        }
    }
#endif
    FILE* f = file(arg(c, 2));
    ret(c, f && host::file_seek(f,arg(c,3),SEEK_SET) == 0 ? FS_OK : FS_ACCESS_ERROR);
}

HLE(coreinit, FSGetStat) { ret(c, stat_path(mem::read_cstr(arg(c, 2)), arg(c, 3))); }

HLE(coreinit, FSGetStatFile) {
#ifdef PMCS_CNFP01
    {
        std::lock_guard lock(g_fs_mutex);
        if (auto it=staged.find(arg(c,2));it!=staged.end()) {
            struct stat st{}; st.st_mode=S_IFREG; fill_stat(arg(c,3),st,it->second.bytes.size());
            return ret(c,FS_OK);
        }
    }
#endif
    FILE* f = file(arg(c, 2));
    struct stat st;
    if (!f || fstat(fileno(f), &st) != 0) { ret(c, FS_NOT_FOUND); return; }
    uint64_t size = UINT64_MAX;
    {
        std::lock_guard<std::mutex> lk(g_fs_mutex);
        auto it = g_files.find(arg(c, 2));
        if (it != g_files.end() && it->second.story) size = game_size(it->second.path, it->second.host, st);
    }
    fill_stat(arg(c, 3), st, size);
    ret(c, FS_OK);
}

HLE(coreinit, FSOpenDir) { ret(c, open_dir(mem::read_cstr(arg(c, 2)), arg(c, 3))); }

HLE(coreinit, FSReadDir) {
    uint32_t out = arg(c, 3);
    std::lock_guard<std::mutex> lk(g_fs_mutex);
    auto it = g_dirs.find(arg(c, 2));
    if (it == g_dirs.end()) { ret(c, FS_NOT_DIR); return; }
    struct dirent* de;
    while ((de = readdir(it->second.d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        struct stat st;
        auto path=it->second.path + "/" + de->d_name;
        auto replacement=mods::content::replacement(it->second.gpath + "/" + de->d_name);
        if(replacement.empty())replacement=overlay_path(it->second.gpath + "/" + de->d_name);
        if(!replacement.empty())path=std::move(replacement);
        if (stat(path.c_str(), &st) != 0) continue;
        const std::string entry = it->second.gpath + "/" + de->d_name;
        fill_stat(out, st, game_size(entry, path, st));
        mem::write_cstr(out + 0x64, de->d_name, 256);
        it->second.read++;
        ret(c, FS_OK);
        return;
    }
    ret(c, FS_END);
}

HLE(coreinit, FSCloseDir) {
    std::lock_guard<std::mutex> lk(g_fs_mutex);
    auto it = g_dirs.find(arg(c, 2));
    if (it != g_dirs.end()) {
        closedir(it->second.d);
        g_dirs.erase(it);
    }
    ret(c, FS_OK);
}

// ---------------------------------------------------------------- nn_save
// Saves live in <save dir>/<account slot or "common">/<path>
static std::string save_path(uint32_t slot, const std::string& p) {
    std::string base = slot == 0xFF ? "/vol/save/common" : "/vol/save/user";
    // nn_save uses both ./data00.bin and data00.bin for the same slot.
    size_t i = 0;
    while (i < p.size()) {
        const size_t end = p.find_first_of("/\\", i);
        const auto part = p.substr(i, end-i);
        if (!part.empty() && part != "." && part != "..") base += "/" + part;
        if (end == std::string::npos) break;
        i = end+1;
    }
    return base;
}

HLE(nn_save, SAVEInit) { ret(c, 0); }
HLE(nn_save, SAVEShutdown) {
#ifdef PMCS_CNFP01
    ret(c,drain_save() ? FS_OK : FS_ACCESS_ERROR);
#endif
}
HLE(nn_save, SAVEInitSaveDir) {
    make_parent_dirs(host_path(save_path(arg(c, 0), "x")));
    ret(c, 0);
}
HLE(nn_save, SAVEFlushQuota) { ret(c, 0); }
HLE(nn_save, SAVEOpenFile) {
    ret(c, open_file(save_path(arg(c, 2), mem::read_cstr(arg(c, 3))), mem::read_cstr(arg(c, 4)), arg(c, 5)));
}
HLE(nn_save, SAVEGetStat) { ret(c, stat_path(save_path(arg(c, 2), mem::read_cstr(arg(c, 3))), arg(c, 4))); }
HLE(nn_save, SAVEOpenDir) {
    std::string gp = save_path(arg(c, 2), mem::read_cstr(arg(c, 3)));
    make_parent_dirs(host_path(gp) + "/");
    ret(c, open_dir(gp, arg(c, 4)));
}

// ---------------------------------------------------------------- save states: open files
#include <algorithm>
#include <vector>

#include "../savestate.h"
#include "../state_file_section.h"
#ifdef PMCS_CNFP01
// nn_save handles refer to the current profile on disk. A staged writer
// has no FILE* yet, and a reader may point into a different playthrough
// after restore. Snapshot only between transactions, with workers parked.
bool pmcs_fs_idle(std::string& why) {
    {
        std::lock_guard lock(g_fs_mutex);
        if (!staged.empty()) { why="save write in progress"; return false; }
        for (auto& [h,f]:g_files) if (f.path.starts_with("/vol/save/")) {
            why="save file open"; return false;
        }
    }
    if (!drain_save()) { why="save commit failed"; return false; }
    return true;
}
#endif
void fs_ss_save(ss::Writer& w) {
    std::lock_guard<std::mutex> lk(g_fs_mutex);
    w.u32(g_next_handle);
    std::vector<uint32_t> keys;
    for (auto& [h, f] : g_files) keys.push_back(h);
    std::sort(keys.begin(), keys.end());
    w.u32((uint32_t)keys.size());
    for (uint32_t h : keys) {
        OpenFile& f = g_files[h];
        w.u32(h);
        w.str(f.path);
        w.str(f.mode);
        w.u64((uint64_t)host::file_tell(f.f));
    }
    keys.clear();
    for (auto& [h, d] : g_dirs) keys.push_back(h);
    std::sort(keys.begin(), keys.end());
    w.u32((uint32_t)keys.size());
    for (uint32_t h : keys) {
        w.u32(h);
        w.str(g_dirs[h].gpath);
        w.u32(g_dirs[h].read);
    }
}

bool fs_ss_check(ss::Reader r,std::string& why) {return ss::check_file_section(r,why);}

void fs_ss_load(ss::Reader& r) {
#ifdef PMCS_CNFP01
    drain_save();
    { std::lock_guard lock(g_fs_mutex); staged.clear(); }
#endif
    std::lock_guard<std::mutex> lk(g_fs_mutex);
    uint32_t next = r.u32();
    for (auto& [h, f] : g_files) fclose(f.f);
    g_files.clear();
    for (auto& [h, d] : g_dirs) closedir(d.d);
    g_dirs.clear();
    uint32_t n = r.u32();
    for (uint32_t i = 0; i < n && r.ok; i++) {
        uint32_t h = r.u32();
        std::string gp = r.str(), mode = r.str();
        uint64_t pos = r.u64();
        // reopening must not truncate or create: writers continue in update mode
        std::string m = mode.find_first_of("wa+") != std::string::npos ? "r+b" : "rb";
        FILE* f = fopen(read_path(gp,m).c_str(), m.c_str());
        if (!f) {
            LOG("[savestate] cannot reopen %s", gp.c_str());
            continue;
        }
        host::file_seek(f,pos,SEEK_SET);
        const std::string hp = read_path(gp,m);
        const bool story = story_store::is_save_file(gp);
        uint64_t limit = UINT64_MAX;
        if (story && mode.find_first_of("wa") == std::string::npos) {
            struct stat st;
            if (fstat(fileno(f), &st) == 0) limit = story_store::game_size(hp, (uint64_t)st.st_size);
        }
        g_files[h] = {f, gp, mode, limit, story, hp};
    }
    n = r.u32();
    for (uint32_t i = 0; i < n && r.ok; i++) {
        uint32_t h = r.u32();
        std::string gp = r.str();
        uint32_t read = r.u32();
        DIR* d = opendir(host_path(gp).c_str());
        if (!d) continue;
        OpenDir od{d, host_path(gp), gp, 0};
        while (od.read < read) {
            struct dirent* de = readdir(d);
            if (!de) break;
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            od.read++;
        }
        g_dirs[h] = od;
    }
    g_next_handle = std::max(g_next_handle, next);
}

HLE(coreinit, FSReadFileWithPos) {
    FILE* f = file(arg(c,6));
    if (!f || host::file_seek(f,arg(c,5),SEEK_SET)) return ret(c,FS_ACCESS_ERROR);
    c->r[8] = arg(c,6);
    hle_impl_coreinit_FSReadFile(c);
}
HLE(coreinit, FSGetPosFile) {
#ifdef PMCS_CNFP01
    {
        std::lock_guard lock(g_fs_mutex);
        if (auto it=staged.find(arg(c,2));it!=staged.end()) {
            st32(arg(c,3),uint32_t(it->second.pos));
            return ret(c,FS_OK);
        }
    }
#endif
    FILE* f = file(arg(c,2));
    int64_t pos = f ? host::file_tell(f) : -1;
    if (pos < 0 || pos > UINT32_MAX) return ret(c,FS_ACCESS_ERROR);
    st32(arg(c,3),uint32_t(pos));
    ret(c,FS_OK);
}
