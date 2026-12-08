/*
 * The camera of the Echo Show as a motion sensor's eye (cammotion.c): libhmcammotion.so, run as hassmic's child through the
 * screen UI's loader (scripts/device/screen.dex loads any JNI library and waits on it):
 *
 *   CLASSPATH=<dir>/screen.dex app_process / Screen <dir>/libhmcammotion.so
 *
 * Why JNI: the Shows' camera is a HAL1 (LEGACY) device, which the NDK camera API does not list, so only the Java
 * android.hardware.Camera reaches it; and from JNI its hidden and private members are as reachable as its public ones.
 *  - app_process has no application, so Camera's constructors would hand null for the package name to native_setup
 *    (a JNI abort): the object is made by the empty constructor and native_setup called directly, as "android" (the
 *    package of uid 1000, which hassmic and so this process run as; that uid holds every permission).
 *  - no callbacks (an interface would need a class of ours): the preview goes into an ImageReader's surface through
 *    the hidden setPreviewSurface (what the camera2 legacy shim uses) and is polled with acquireLatestImage.
 *
 * Protocol (stdout, a line each):
 *   ready <w> <h>          the preview runs at that size
 *   g <hex>                every frame: the luma averaged over a GW x GH grid, row by row, two hex digits a cell
 * stdin: its end (hassmic gone or done) ends the process, and the camera with it.  Exit codes: 2 no JNI env, 3 the
 * camera did not open or start, 4 no frame for 10 s.  Messages on stderr (hassmic's log).
 */
#include <jni.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define GW 32
#define GH 24
#define PW 176          /* the smallest preview size of crown, checkers, cronos */
#define PH 144
#define FPS 6

static JavaVM *vm;

static void say(const char *s) { fprintf(stderr, "hmcammotion: %s\n", s); }

static int failed(JNIEnv *env, const char *what)
{
    if (!(*env)->ExceptionCheck(env)) return 0;
    fprintf(stderr, "hmcammotion: %s threw:\n", what);
    (*env)->ExceptionDescribe(env);
    (*env)->ExceptionClear(env);
    return 1;
}

static long long mono_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void *stdin_watch(void *a)
{
    (void)a; char b[64];
    while (read(0, b, sizeof b) > 0) ;
    exit(0);
}

static jobject camera_open(JNIEnv *env, int id)
{
    jclass cc = (*env)->FindClass(env, "android/hardware/Camera");
    if (failed(env, "Camera class") || !cc) return NULL;
    jmethodID init = (*env)->GetMethodID(env, cc, "<init>", "()V");
    jobject cam;
    if (init) cam = (*env)->NewObject(env, cc, init);
    else { (*env)->ExceptionClear(env); cam = (*env)->AllocObject(env, cc); }
    if (failed(env, "new Camera") || !cam) return NULL;
    jclass wc = (*env)->FindClass(env, "java/lang/ref/WeakReference");
    jobject weak = (*env)->NewObject(env, wc, (*env)->GetMethodID(env, wc, "<init>", "(Ljava/lang/Object;)V"), cam);
    jmethodID setup = (*env)->GetMethodID(env, cc, "native_setup", "(Ljava/lang/Object;IILjava/lang/String;)I");
    if (failed(env, "native_setup lookup") || !setup) return NULL;
    jint r = (*env)->CallIntMethod(env, cam, setup, weak, id, -2 /* CAMERA_HAL_API_VERSION_NORMAL_CONNECT */,
                                   (*env)->NewStringUTF(env, "android"));
    if (failed(env, "native_setup")) return NULL;
    if (r) { fprintf(stderr, "hmcammotion: native_setup: %d\n", r); return NULL; }
    return cam;
}

static int configure(JNIEnv *env, jobject cam)
{
    jclass cc = (*env)->GetObjectClass(env, cam);
    jobject p = (*env)->CallObjectMethod(env, cam, (*env)->GetMethodID(env, cc, "getParameters", "()Landroid/hardware/Camera$Parameters;"));
    if (failed(env, "getParameters") || !p) return -1;
    jclass pc = (*env)->GetObjectClass(env, p);
    (*env)->CallVoidMethod(env, p, (*env)->GetMethodID(env, pc, "setPreviewSize", "(II)V"), PW, PH);
    (*env)->CallVoidMethod(env, p, (*env)->GetMethodID(env, pc, "setPreviewFpsRange", "(II)V"), FPS * 1000, FPS * 1000);
    if (failed(env, "parameters")) return -1;
    (*env)->CallVoidMethod(env, cam, (*env)->GetMethodID(env, cc, "setParameters", "(Landroid/hardware/Camera$Parameters;)V"), p);
    if (failed(env, "setParameters")) {          /* the fixed rate refused: the size alone */
        p = (*env)->CallObjectMethod(env, cam, (*env)->GetMethodID(env, cc, "getParameters", "()Landroid/hardware/Camera$Parameters;"));
        (*env)->CallVoidMethod(env, p, (*env)->GetMethodID(env, pc, "setPreviewSize", "(II)V"), PW, PH);
        (*env)->CallVoidMethod(env, cam, (*env)->GetMethodID(env, cc, "setParameters", "(Landroid/hardware/Camera$Parameters;)V"), p);
        if (failed(env, "setParameters (size only)")) return -1;
    }
    return 0;
}

static void *cam_thread(void *a)
{
    (void)a; JNIEnv *env;
    if ((*vm)->AttachCurrentThread(vm, &env, NULL)) exit(2);
    setvbuf(stdout, NULL, _IOLBF, 0);
    pthread_t t; pthread_create(&t, NULL, stdin_watch, NULL);

    jobject cam = camera_open(env, 0);
    if (!cam || configure(env, cam)) { say("camera did not open"); exit(3); }
    jclass cc = (*env)->GetObjectClass(env, cam);

    jclass rc = (*env)->FindClass(env, "android/media/ImageReader");
    jobject rd = (*env)->CallStaticObjectMethod(env, rc, (*env)->GetStaticMethodID(env, rc, "newInstance", "(IIII)Landroid/media/ImageReader;"),
                                                PW, PH, 0x23 /* YUV_420_888 */, 3);
    if (failed(env, "ImageReader") || !rd) exit(3);
    jobject surf = (*env)->CallObjectMethod(env, rd, (*env)->GetMethodID(env, rc, "getSurface", "()Landroid/view/Surface;"));
    (*env)->CallVoidMethod(env, cam, (*env)->GetMethodID(env, cc, "setPreviewSurface", "(Landroid/view/Surface;)V"), surf);
    if (failed(env, "setPreviewSurface")) exit(3);
    (*env)->CallVoidMethod(env, cam, (*env)->GetMethodID(env, cc, "startPreview", "()V"));
    if (failed(env, "startPreview")) exit(3);
    printf("ready %d %d\n", PW, PH);

    jmethodID acquire = (*env)->GetMethodID(env, rc, "acquireLatestImage", "()Landroid/media/Image;");
    jclass ic = (*env)->FindClass(env, "android/media/Image");
    jmethodID planes = (*env)->GetMethodID(env, ic, "getPlanes", "()[Landroid/media/Image$Plane;");
    jmethodID iclose = (*env)->GetMethodID(env, ic, "close", "()V");
    jmethodID iw = (*env)->GetMethodID(env, ic, "getWidth", "()I"), ih = (*env)->GetMethodID(env, ic, "getHeight", "()I");
    jclass plc = (*env)->FindClass(env, "android/media/Image$Plane");
    jmethodID pbuf = (*env)->GetMethodID(env, plc, "getBuffer", "()Ljava/nio/ByteBuffer;");
    jmethodID prs = (*env)->GetMethodID(env, plc, "getRowStride", "()I"), pps = (*env)->GetMethodID(env, plc, "getPixelStride", "()I");
    if (failed(env, "Image methods")) exit(3);

    long long last = mono_ms();
    static const char hex[] = "0123456789abcdef";
    char line[2 + GW * GH * 2 + 2];
    for (;;) {
        (*env)->PushLocalFrame(env, 16);
        jobject img = (*env)->CallObjectMethod(env, rd, acquire);
        if (failed(env, "acquireLatestImage")) img = NULL;
        if (!img) {
            (*env)->PopLocalFrame(env, NULL);
            if (mono_ms() - last > 10000) { say("no frame for 10 s"); exit(4); }
            usleep(30000);
            continue;
        }
        last = mono_ms();
        int w = (*env)->CallIntMethod(env, img, iw), h = (*env)->CallIntMethod(env, img, ih);
        jobjectArray pa = (*env)->CallObjectMethod(env, img, planes);
        jobject y = pa ? (*env)->GetObjectArrayElement(env, pa, 0) : NULL;
        const uint8_t *px = y ? (*env)->GetDirectBufferAddress(env, (*env)->CallObjectMethod(env, y, pbuf)) : NULL;
        int rs = y ? (*env)->CallIntMethod(env, y, prs) : 0, ps = y ? (*env)->CallIntMethod(env, y, pps) : 0;
        if (failed(env, "image planes") || !px || w <= 0 || h <= 0 || ps <= 0) {
            (*env)->CallVoidMethod(env, img, iclose); (*env)->ExceptionClear(env);
            (*env)->PopLocalFrame(env, NULL); continue;
        }
        char *o = line; *o++ = 'g'; *o++ = ' ';
        for (int gy = 0; gy < GH; gy++)
            for (int gx = 0; gx < GW; gx++) {
                int x0 = gx * w / GW, x1 = (gx + 1) * w / GW, y0 = gy * h / GH, y1 = (gy + 1) * h / GH;
                unsigned s = 0, n = 0;
                for (int yy = y0; yy < y1; yy++)
                    for (int xx = x0; xx < x1; xx++) { s += px[yy * rs + xx * ps]; n++; }
                unsigned v = n ? s / n : 0;
                *o++ = hex[v >> 4]; *o++ = hex[v & 15];
            }
        *o++ = '\n'; *o = 0;
        (*env)->CallVoidMethod(env, img, iclose);
        (*env)->ExceptionClear(env);
        (*env)->PopLocalFrame(env, NULL);
        if (fputs(line, stdout) == EOF) exit(0);
    }
    return NULL;
}

JNIEXPORT jint JNI_OnLoad(JavaVM *v, void *r)
{
    (void)r; vm = v;
    pthread_t t;
    if (pthread_create(&t, NULL, cam_thread, NULL)) return -1;
    return JNI_VERSION_1_6;
}
