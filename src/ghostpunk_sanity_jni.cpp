#include "engine_sanity.h"

#include <jni.h>

using namespace absenscraft::sanity;

extern "C" JNIEXPORT jdouble JNICALL Java_com_ghostpunk_sanity_NativeSanity_clamp0(JNIEnv*,jclass,jdouble value)
{
    return Clamp(value);
}

extern "C" JNIEXPORT jint JNICALL Java_com_ghostpunk_sanity_NativeSanity_stage0(JNIEnv*,jclass,jdouble value)
{
    return static_cast<jint>(GetStage(value));
}

extern "C" JNIEXPORT jdouble JNICALL Java_com_ghostpunk_sanity_NativeSanity_delta0(JNIEnv*,jclass,jboolean inRealm,jdouble drainPerMinute,jint blockLight)
{
    return DeltaPerSecond({inRealm==JNI_TRUE,drainPerMinute,blockLight});
}

extern "C" JNIEXPORT jdouble JNICALL Java_com_ghostpunk_sanity_NativeSanity_step0(JNIEnv*,jclass,jdouble current,jboolean inRealm,jdouble drainPerMinute,jint blockLight,jint seconds)
{
    return Step(current,{inRealm==JNI_TRUE,drainPerMinute,blockLight},seconds);
}

extern "C" JNIEXPORT jdouble JNICALL Java_com_ghostpunk_sanity_NativeSanity_lose0(JNIEnv*,jclass,jdouble current,jdouble amount)
{
    return Lose(current,amount);
}

extern "C" JNIEXPORT jdouble JNICALL Java_com_ghostpunk_sanity_NativeSanity_restore0(JNIEnv*,jclass,jdouble current,jdouble amount)
{
    return Restore(current,amount);
}
