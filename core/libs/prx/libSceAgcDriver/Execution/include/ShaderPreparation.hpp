#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_SHADERPREPARATION_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_SHADERPREPARATION_HPP

#include <memory>

namespace AgcDriver::DriverDetail {

struct ShaderSnapshot;
struct PreparedShaderState;

class ShaderAbiMutation {
public:
    ShaderAbiMutation();
    ~ShaderAbiMutation();
    ShaderAbiMutation(const ShaderAbiMutation&) = delete;
    ShaderAbiMutation& operator=(const ShaderAbiMutation&) = delete;
};

class ShaderPreparationTransaction {
public:
    ShaderPreparationTransaction();
    ~ShaderPreparationTransaction();
    ShaderPreparationTransaction(const ShaderPreparationTransaction&) = delete;
    ShaderPreparationTransaction& operator=(const ShaderPreparationTransaction&) = delete;
    PreparedShaderState& Edit(const ShaderSnapshot& snapshot);
    const PreparedShaderState& Read(const ShaderSnapshot& snapshot) const;
    bool Tracks(const ShaderSnapshot& snapshot) const;
    static bool CanReuseCommitted();
    void Hold();
    void Commit();

private:
    struct State;
    State* root = nullptr;
    bool ownsRoot = false;
    bool committed = false;
};

}

#endif
