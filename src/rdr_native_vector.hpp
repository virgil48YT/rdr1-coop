#pragma once
#include <types.h>

// ScriptHookRDR 1.5.2 copies vector returns to 64-bit slots. RAGE reads
// vector inputs as three consecutive floats before that copy-back.
class alignas(16) NativeVector {
public:
    NativeVector() = default;
    explicit NativeVector(Vector3 input) : slots_{input.x, input.y, input.z} {}
    float* data() { return slots_; }
    Vector3 result() const { return {slots_[0], slots_[2], slots_[4]}; }

private:
    float slots_[8]{};
};
static_assert(sizeof(NativeVector) >= 24);
