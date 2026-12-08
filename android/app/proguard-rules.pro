# libply.so's JNI functions are found by name
# (Java_com_ashikamaji_ply_engine_NativeEngine_native*): keep the class and
# its native methods exactly as named.
-keep class com.ashikamaji.ply.engine.NativeEngine {
    native <methods>;
}
