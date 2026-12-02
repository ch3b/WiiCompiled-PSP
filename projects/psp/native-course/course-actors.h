#pragma once

#include <memory>
#include <psptypes.h>

class CourseActors {
public:
    struct View {
        ScePspFVector3 eye, forward, right, up;
        float slopeX, slopeY;
    };

    bool Load(const char* path, unsigned course);
    unsigned Draw(const View& view, bool translucent);
    void BeginFrame() { written_ = 0; }

private:
    struct Free {
        void operator()(void* ptr) const;
    };
    std::unique_ptr<unsigned char, Free> pack_;
    std::unique_ptr<unsigned char, Free> vertices_;
    unsigned course_ = 0;
    unsigned capacity_ = 0;
    unsigned written_ = 0;
};
