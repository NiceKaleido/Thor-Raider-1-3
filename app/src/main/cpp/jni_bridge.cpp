#include "game_font.h"
#include "classic_model.h"
#include "game_state.h"
#include "trm_model.h"
#include "platform_android.h"
#include "xrt/clock.h"
#include "xrt/runtime.h"
#include "xrt/steam.h"
#include "xrt/win32.h"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <pthread.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <filesystem>
#include <string>
#include <thread>

namespace {

JavaVM* gVm = nullptr;
bool gInitialized = false;

std::string str(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string r = c;
    env->ReleaseStringUTFChars(s, c);
    return r;
}

void redirectStderr() {
    static bool done = false;
    if (done) return;
    done = true;
    int fds[2];
    if (pipe(fds) != 0) return;
    dup2(fds[1], STDERR_FILENO);
    setvbuf(stderr, nullptr, _IOLBF, 0);
    std::thread([fd = fds[0]] {
        char buf[1024];
        std::string line;
        ssize_t n;
        while ((n = read(fd, buf, sizeof buf)) > 0) {
            for (ssize_t i = 0; i < n; ++i) {
                if (buf[i] == '\n' || buf[i] == '\r') {
                    if (!line.empty()) __android_log_write(ANDROID_LOG_INFO, "ThorRaider", line.c_str());
                    line.clear();
                } else {
                    line += buf[i];
                }
            }
        }
    }).detach();
}

void initRuntime(const std::string& install, const std::string& data, const std::string& cache) {
    if (gInitialized) return;
    gInitialized = true;
    xrt::Runtime& rt = xrt::Runtime::get();
    xrt::registerKernel32(rt);
    xrt::registerStubs(rt);
    xrt::registerSteam(rt);
    xrt::registerUser32(rt);
    xrt::registerOpenGL(rt);
    xrt::registerWinmm(rt);
    xrt::setPlatform(&thor::androidPlatform());
    rt.installCrashHandler();
    xrt::win32::paths().root = install;
    xrt::win32::paths().writable = data;
    xrt::TranslationOptions to;
    to.cacheDir = cache;
    to.hookRvas = thor::hudHookRvas();
    rt.setTranslationOptions(to);
    thor::trackGameFiles();
    rt.setSearchRoot(install);
}

struct GameArgs {
    std::string install, data, cache;
};

void* gameMain(void* p) {
    std::unique_ptr<GameArgs> a(static_cast<GameArgs*>(p));
    xrt::Runtime& rt = xrt::Runtime::get();
    std::string err;
    xrt::Module* exe = rt.loadModule(a->install + "/tomb123.exe", &err);
    if (!exe) {
        fprintf(stderr, "xrt: load failed: %s\n", err.c_str());
        return nullptr;
    }
    rt.startProcess(*exe);
    return nullptr;
}

}

extern "C" {

JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    gVm = vm;
    redirectStderr();
    return JNI_VERSION_1_6;
}

JNIEXPORT jstring JNICALL Java_dev_thorraider_tr123_NativeBridge_pretranslate(JNIEnv* env, jobject, jstring jinstall, jstring jcache,
                                                                              jobject listener) {
    std::string install = str(env, jinstall), cache = str(env, jcache);
    jclass cls = env->GetObjectClass(listener);
    jmethodID onProgress = env->GetMethodID(cls, "onProgress", "(Ljava/lang/String;F)V");
    // Progress comes from the translator's worker threads: they need a global reference, a local one is only
    // valid on this thread.
    jobject listenerRef = env->NewGlobalRef(listener);
    struct Release {
        JNIEnv* env;
        jobject ref;
        ~Release() { env->DeleteGlobalRef(ref); }
    } release{env, listenerRef};
    std::filesystem::create_directories(cache);
    const char* files[] = {"tomb123.exe", "1/tomb1.dll", "2/tomb2.dll", "3/tomb3.dll"};
    for (const char* f : files) {
        xrt::TranslationOptions to;
        to.cacheDir = cache;
        to.hookRvas = thor::hudHookRvas();
        std::string name = f;
        JNIEnv* callerEnv = env;
        to.progress = [&](const std::string&, double p) {
            JNIEnv* e = nullptr;
            bool attached = false;
            if (gVm->GetEnv(reinterpret_cast<void**>(&e), JNI_VERSION_1_6) != JNI_OK) {
                gVm->AttachCurrentThread(&e, nullptr);
                attached = true;
            }
            jstring s = e->NewStringUTF(name.c_str());
            e->CallVoidMethod(listenerRef, onProgress, s, jfloat(p));
            e->DeleteLocalRef(s);
            if (attached) gVm->DetachCurrentThread();
        };
        (void)callerEnv;
        std::string err;
        if (!xrt::pretranslate(install + "/" + f, to, &err)) return env->NewStringUTF((name + ": " + err).c_str());
    }
    size_t pruned = xrt::pruneTranslationCache(cache);
    if (pruned) fprintf(stderr, "xrt: removed %zu stale translation cache entries\n", pruned);
    return nullptr;
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_setSurface(JNIEnv* env, jobject, jobject surface) {
    thor::androidPlatform().setWindow(surface ? ANativeWindow_fromSurface(env, surface) : nullptr);
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_startGame(JNIEnv* env, jobject, jstring jinstall, jstring jdata,
                                                                         jstring jcache, jint driverMode, jstring jargs, jint fps) {
    auto* a = new GameArgs{str(env, jinstall), str(env, jdata), str(env, jcache)};
    std::filesystem::create_directories(a->data);
    xrt::win32::commandLineArgs() = str(env, jargs);
    initRuntime(a->install, a->data, a->cache);
    thor::androidPlatform().setDriverMode(driverMode);
    thor::androidPlatform().setFpsLimit(fps);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64u << 20);
    pthread_t t;
    pthread_create(&t, &attr, gameMain, a);
    pthread_attr_destroy(&attr);
    pthread_detach(t);
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_setGameHudHidden(JNIEnv*, jobject, jboolean hidden) {
    thor::setGameHudHidden(hidden);
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_setPhotoMenuHidden(JNIEnv*, jobject, jboolean hidden) {
    thor::setPhotoMenuHidden(hidden);
}

JNIEXPORT jobjectArray JNICALL Java_dev_thorraider_tr123_NativeBridge_inventory(JNIEnv* env, jobject) {
    std::vector<thor::InventoryItem> items = thor::readInventory();
    jobjectArray out = env->NewObjectArray(jsize(items.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        std::string row = std::to_string(it.ring) + "|" + std::to_string(it.object) + "|" + std::to_string(it.qty) + "|" + it.name + "|" + it.model + "|" +
                          std::to_string(it.ringPitch) + "|" + std::to_string(it.itemPitch) + "|" + std::to_string(it.itemYaw);
        jstring js = env->NewStringUTF(row.c_str());
        env->SetObjectArrayElement(out, jsize(i), js);
        env->DeleteLocalRef(js);
    }
    return out;
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_useItem(JNIEnv*, jobject, jint object) { thor::queueUseItem(object); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_setPaused(JNIEnv*, jobject, jboolean paused) {
    fprintf(stderr, "game %s\n", paused ? "paused" : "resumed");
    xrt::setGamePaused(paused);
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_levelStats(JNIEnv* env, jobject) {
    thor::LevelStats st = thor::readStats();
    jint v[9] = {st.valid ? 1 : 0, st.timer, st.ammoUsed, st.hits, st.distance, st.kills, st.secrets, st.mediHalves, st.secretFlags};
    jintArray out = env->NewIntArray(9);
    env->SetIntArrayRegion(out, 0, 9, v);
    return out;
}

JNIEXPORT jobjectArray JNICALL Java_dev_thorraider_tr123_NativeBridge_saveSlots(JNIEnv* env, jobject, jint game) {
    std::vector<thor::SaveSlot> slots = thor::readSaveSlots(game);
    jobjectArray out = env->NewObjectArray(jsize(slots.size()), env->FindClass("java/lang/String"), nullptr);
    for (size_t i = 0; i < slots.size(); ++i) {
        const auto& s = slots[i];
        std::string row = std::to_string(s.slot) + "|" + (s.used ? "1" : "0") + "|" + std::to_string(s.number) + "|" + std::to_string(s.level) + "|" +
                          std::to_string(s.timer) + "|" + s.levelName;
        jstring js = env->NewStringUTF(row.c_str());
        env->SetObjectArrayElement(out, jsize(i), js);
        env->DeleteLocalRef(js);
    }
    return out;
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_mapState(JNIEnv* env, jobject) {
    thor::MapState st = thor::readMapState();
    jint v[8] = {st.valid ? 1 : 0, st.level, st.x, st.y, st.z, st.yaw, st.room, st.roomCount};
    jintArray out = env->NewIntArray(8);
    env->SetIntArrayRegion(out, 0, 8, v);
    return out;
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_mapItems(JNIEnv* env, jobject) {
    std::vector<thor::MapItem> items = thor::readMapItems();
    std::vector<jint> v;
    for (const auto& it : items) v.insert(v.end(), {it.kind, it.object, it.x, it.y, it.z, it.state, it.room});
    jintArray out = env->NewIntArray(jsize(v.size()));
    if (!v.empty()) env->SetIntArrayRegion(out, 0, jsize(v.size()), v.data());
    return out;
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_room(JNIEnv* env, jobject, jint room) {
    std::vector<int> v = thor::readRoom(room);
    jintArray out = env->NewIntArray(jsize(v.size()));
    if (!v.empty()) env->SetIntArrayRegion(out, 0, jsize(v.size()), reinterpret_cast<const jint*>(v.data()));
    return out;
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_quickSave(JNIEnv*, jobject, jint slot) { thor::queueQuickSave(slot); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_quickLoad(JNIEnv*, jobject, jint slot) { thor::queueQuickLoad(slot); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_titleLoad(JNIEnv*, jobject, jint slot) { thor::queueTitleLoad(slot); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_chooseItem(JNIEnv*, jobject, jint object) { thor::queueChooseItem(object); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_holster(JNIEnv*, jobject) { thor::queueHolster(); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_photoMode(JNIEnv*, jobject, jboolean on) { thor::queuePhotoMode(on); }

JNIEXPORT jboolean JNICALL Java_dev_thorraider_tr123_NativeBridge_photoActive(JNIEnv*, jobject) { return thor::photoModeActive(); }

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_photoOptions(JNIEnv* env, jobject) {
    std::vector<jint> v;
    for (const auto& o : thor::readPhotoOptions()) v.insert(v.end(), {o.index, o.textId, o.type, o.value, o.step, o.min, o.max});
    jintArray out = env->NewIntArray(jsize(v.size()));
    if (!v.empty()) env->SetIntArrayRegion(out, 0, jsize(v.size()), v.data());
    return out;
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_photoSet(JNIEnv*, jobject, jint option, jint value) { thor::queuePhotoSet(option, value); }

JNIEXPORT jint JNICALL Java_dev_thorraider_tr123_NativeBridge_photoOutfitUnlocks(JNIEnv*, jobject) { return jint(thor::photoOutfitUnlocks()); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_requestScreenshot(JNIEnv*, jobject) { thor::androidPlatform().requestCapture(); }

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_takeScreenshot(JNIEnv* env, jobject) {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    if (!thor::androidPlatform().takeCapture(px, w, h)) return nullptr;
    jintArray out = env->NewIntArray(jsize(px.size() + 2));
    jint dims[2] = {w, h};
    env->SetIntArrayRegion(out, 0, 2, dims);
    env->SetIntArrayRegion(out, 2, jsize(px.size()), reinterpret_cast<const jint*>(px.data()));
    return out;
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_playSound(JNIEnv*, jobject, jint sfx) { thor::queueSound(sfx); }

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_setControllerType(JNIEnv*, jobject, jint type) {
    xrt::steam::controllerType() = type;
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_setFps(JNIEnv*, jobject, jint fps) {
    thor::androidPlatform().setFpsLimit(fps);
}

JNIEXPORT jint JNICALL Java_dev_thorraider_tr123_NativeBridge_currentGame(JNIEnv*, jobject) { return xrt::currentGame(); }

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_laraStatus(JNIEnv* env, jobject) {
    thor::LaraStatus s = thor::readLaraStatus();
    jint v[17] = {s.game, s.inLevel ? 1 : 0, s.health, s.air, s.airMax, s.sprint, s.gunType};
    for (int t = 1; t <= 8; ++t) v[6 + t] = s.ammo[t];
    v[15] = s.gunStatus;
    v[16] = s.modern;
    jintArray out = env->NewIntArray(17);
    env->SetIntArrayRegion(out, 0, 17, v);
    return out;
}

namespace {
std::mutex gModelMu;
std::vector<std::unique_ptr<thor::TrmModel>> gModels;
}

JNIEXPORT jint JNICALL Java_dev_thorraider_tr123_NativeBridge_loadModel(JNIEnv* env, jobject, jstring jpath, jstring jtex) {
    auto m = std::make_unique<thor::TrmModel>();
    std::string err;
    if (!thor::loadTrmModel(str(env, jpath), str(env, jtex), *m, &err)) {
        fprintf(stderr, "model: %s\n", err.c_str());
        return -1;
    }
    std::lock_guard g(gModelMu);
    gModels.push_back(std::move(m));
    return jint(gModels.size() - 1);
}

JNIEXPORT jstring JNICALL Java_dev_thorraider_tr123_NativeBridge_levelFile(JNIEnv* env, jobject, jint game) {
    return env->NewStringUTF(thor::currentLevelFile(game).c_str());
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_renderLevelMap(JNIEnv* env, jobject, jstring jinstall, jint game, jstring jlevel,
                                                                              jint x, jint y, jint z, jboolean iso) {
    static thor::LevelMapImage images[2];
    std::string level = str(env, jlevel);
    if (level.empty()) return nullptr;
    thor::LevelMapImage& img = images[iso ? 1 : 0];
    if (!thor::renderLevelMap(str(env, jinstall) + "/" + level, game, x, y, z, iso, img)) return nullptr;
    if (img.unchanged) return nullptr;
    constexpr int kHeader = 6;
    jintArray out = env->NewIntArray(jsize(kHeader + img.rgba.size()));
    jint head[kHeader] = {img.width, img.height, jint(img.originX * 100), jint(img.originY * 100), jint(img.tile * 1000), jint(img.heightScale * 1000000)};
    env->SetIntArrayRegion(out, 0, kHeader, head);
    env->SetIntArrayRegion(out, kHeader, jsize(img.rgba.size()), reinterpret_cast<const jint*>(img.rgba.data()));
    return out;
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_levelSprite(JNIEnv* env, jobject, jstring jinstall, jint game, jstring jlevel, jint object) {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    if (!thor::levelSprite(str(env, jinstall) + "/" + str(env, jlevel), game, object, px, w, h)) return nullptr;
    jintArray out = env->NewIntArray(jsize(px.size() + 2));
    jint dims[2] = {w, h};
    env->SetIntArrayRegion(out, 0, 2, dims);
    env->SetIntArrayRegion(out, 2, jsize(px.size()), reinterpret_cast<const jint*>(px.data()));
    return out;
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_levelSecrets(JNIEnv* env, jobject, jstring jinstall, jint game, jstring jlevel) {
    std::string level = str(env, jlevel);
    std::vector<jint> v;
    if (!level.empty())
        for (const auto& s : thor::levelSecrets(str(env, jinstall) + "/" + level, game)) v.insert(v.end(), {s.cx, s.cz, s.h, s.index});
    jintArray out = env->NewIntArray(jsize(v.size()));
    if (!v.empty()) env->SetIntArrayRegion(out, 0, jsize(v.size()), v.data());
    return out;
}

JNIEXPORT jint JNICALL Java_dev_thorraider_tr123_NativeBridge_loadClassicModel(JNIEnv* env, jobject, jstring jinstall, jint game, jstring jlevel,
                                                                                jint object) {
    std::string level = str(env, jlevel);
    if (level.empty()) return -1;
    auto m = std::make_unique<thor::TrmModel>();
    std::string err;
    if (!thor::loadClassicModel(str(env, jinstall) + "/" + level, game, uint32_t(object), *m, &err)) {
        fprintf(stderr, "classic model %d: %s\n", object, err.c_str());
        return -1;
    }
    std::lock_guard g(gModelMu);
    gModels.push_back(std::move(m));
    return jint(gModels.size() - 1);
}

JNIEXPORT jint JNICALL Java_dev_thorraider_tr123_NativeBridge_loadAlignedModel(JNIEnv* env, jobject, jstring jpath, jstring jtex, jstring jinstall,
                                                                                jint game, jstring jlevel, jint object) {
    auto m = std::make_unique<thor::TrmModel>();
    std::string err;
    if (!thor::loadTrmModel(str(env, jpath), str(env, jtex), *m, &err)) {
        fprintf(stderr, "model: %s\n", err.c_str());
        return -1;
    }
    std::string level = str(env, jlevel);
    thor::TrmModel ref;
    if (!level.empty() && thor::loadClassicModel(str(env, jinstall) + "/" + level, game, uint32_t(object), ref, &err)) thor::alignTrmModel(*m, ref);
    std::lock_guard g(gModelMu);
    gModels.push_back(std::move(m));
    return jint(gModels.size() - 1);
}

JNIEXPORT jboolean JNICALL Java_dev_thorraider_tr123_NativeBridge_renderModel(JNIEnv* env, jobject, jint handle, jfloat yaw, jfloat pitch,
                                                                              jfloat objectPitch, jint size, jobject buffer) {
    thor::TrmModel* m;
    {
        std::lock_guard g(gModelMu);
        if (handle < 0 || size_t(handle) >= gModels.size()) return JNI_FALSE;
        m = gModels[size_t(handle)].get();
    }
    void* dst = env->GetDirectBufferAddress(buffer);
    if (!dst || env->GetDirectBufferCapacity(buffer) < jlong(size) * size * 4) return JNI_FALSE;
    thor::renderTrmModel(*m, yaw, pitch, size, static_cast<uint8_t*>(dst), objectPitch);
    return JNI_TRUE;
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_loadImage(JNIEnv* env, jobject, jstring jpath, jint maxWidth,
                                                                              jobject pixelBuffer) {
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    if (!thor::loadDdsImage(str(env, jpath), maxWidth, px, w, h)) return nullptr;
    void* dst = env->GetDirectBufferAddress(pixelBuffer);
    jlong cap = env->GetDirectBufferCapacity(pixelBuffer);
    if (!dst || cap < jlong(px.size())) return nullptr;
    std::memcpy(dst, px.data(), px.size());
    jint dims[2] = {w, h};
    jintArray out = env->NewIntArray(2);
    env->SetIntArrayRegion(out, 0, 2, dims);
    return out;
}

JNIEXPORT jintArray JNICALL Java_dev_thorraider_tr123_NativeBridge_loadFont(JNIEnv* env, jobject, jstring jpath, jobject pixelBuffer) {
    thor::GameFont font;
    std::string err;
    if (!thor::loadGameFont(str(env, jpath), font, &err)) {
        fprintf(stderr, "font: %s\n", err.c_str());
        return nullptr;
    }
    if (pixelBuffer) {
        void* dst = env->GetDirectBufferAddress(pixelBuffer);
        jlong cap = env->GetDirectBufferCapacity(pixelBuffer);
        if (dst && cap >= jlong(font.pixels.size())) std::memcpy(dst, font.pixels.data(), font.pixels.size());
    }
    std::vector<jint> table = {font.width, font.height, jint(font.glyphs.size())};
    for (const auto& g : font.glyphs) {
        table.push_back(jint(g.codepoint));
        table.push_back(g.x);
        table.push_back(g.y);
        table.push_back(g.w);
        table.push_back(g.h);
        table.push_back(g.baseline);
    }
    jintArray out = env->NewIntArray(jsize(table.size()));
    env->SetIntArrayRegion(out, 0, jsize(table.size()), table.data());
    return out;
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_key(JNIEnv*, jobject, jint vk, jint scan, jboolean down) {
    xrt::InputEvent e{xrt::InputEvent::Key};
    e.vk = uint32_t(vk);
    e.scan = uint32_t(scan);
    e.down = down;
    thor::androidPlatform().pushEvent(e);
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_pad(JNIEnv*, jobject, jint buttons, jint lt, jint rt, jint lx, jint ly,
                                                                   jint rx, jint ry) {
    xrt::PadState p;
    p.connected = true;
    p.buttons = uint16_t(buttons);
    p.leftTrigger = uint8_t(lt);
    p.rightTrigger = uint8_t(rt);
    p.lx = int16_t(lx);
    p.ly = int16_t(ly);
    p.rx = int16_t(rx);
    p.ry = int16_t(ry);
    thor::androidPlatform().setPad(p);
}

JNIEXPORT void JNICALL Java_dev_thorraider_tr123_NativeBridge_focus(JNIEnv*, jobject, jboolean gained) {
    thor::androidPlatform().pushEvent({gained ? xrt::InputEvent::FocusGained : xrt::InputEvent::FocusLost});
}

JNIEXPORT jstring JNICALL Java_dev_thorraider_tr123_NativeBridge_glInfo(JNIEnv* env, jobject) {
    return env->NewStringUTF(thor::androidPlatform().glInfo().c_str());
}

}
