#pragma once
#include <memory>

class LO;

// One correspondence map covers the entire recursive clone, including siblings
// that do not exist yet when their owner is copied. References into that map
// are redirected after the outermost clone completes; world references stay.
class LoCloneScope
{
public:
    explicit LoCloneScope(bool presentation = false);
    static bool IsPresentation();
    ~LoCloneScope();
    LoCloneScope(const LoCloneScope&) = delete;
    LoCloneScope& operator=(const LoCloneScope&) = delete;
    void Record(LO* source, LO* target);
    LO* Find(LO* source) const;
    void Finish();
    // Resolve a complete import phase before a nested clone starts post-load
    // callbacks. The outer scope still owns and retains the shared mapping.
    void ResolveReferences();

private:
    struct Context;
    static thread_local Context* current;
    std::unique_ptr<Context> owned;
    Context* context;
};
