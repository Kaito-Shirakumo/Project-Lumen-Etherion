#include <jni.h>
#include "../pmcs_touch.h"
#include "../gfx/display_modes.h"
#include "../overlay/overlay.h"

extern "C" JNIEXPORT jboolean JNICALL Java_org_pmcsrecomp_colorsplash_GameActivity_nativePanel(
        JNIEnv*, jclass, jint action, jint id, jfloat nx, jfloat ny) {
    if (action==3) { pmcs::panel.reset(); return true; }
    if (action==2) { pmcs::panel.lift(1,id,false); return true; }
    if (overlay::is_open() || overlay::captures()) return false;
    if (!pmcs::handheld()) return true; // Consume game touches without synthesizing SDL mouse clicks.
    float left,top,w,h;
    if (!gfx::main_picture(&left,&top,&w,&h)) return true;
    const float x=(nx-left)/w,y=(ny-top)/h;
    if (action==0) {
        if (x>=0 && x<=1 && y>=0 && y<=1) pmcs::panel.press(1,id,1,x,y);
    } else pmcs::panel.move(1,id,1,x,y);
    return true;
}
