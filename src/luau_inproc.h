#pragma once
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

#ifdef RENOVICE_EMBED_LUAU
#include "Luau/BytecodeBuilder.h"
#include "Luau/Common.h"
#include "Luau/Compiler.h"
#include "Luau/ExperimentalFlags.h"
#include "Luau/Parser.h"

namespace renovice_luau {

inline void set_bool_flag(std::string_view name, bool state) {
    for (Luau::FValue<bool>* flag = Luau::FValue<bool>::list; flag; flag = flag->next) {
        if (name == flag->name) {
            flag->value = state;
            return;
        }
    }
}

inline void set_int_flag(std::string_view name, int value) {
    for (Luau::FValue<int>* flag = Luau::FValue<int>::list; flag; flag = flag->next) {
        if (name == flag->name) {
            flag->value = value;
            return;
        }
    }
}

inline int get_int_flag(std::string_view name, int fallback) {
    for (Luau::FValue<int>* flag = Luau::FValue<int>::list; flag; flag = flag->next) {
        if (name == flag->name) return flag->value;
    }
    return fallback;
}

inline void ensure_defaults_initialized(int& default_inline_threshold, int& default_missing_args_const) {
    static bool initialized = false;
    static int saved_threshold = 0;
    static int saved_missing = 1;
    if (!initialized) {
        // Match CLI/src/Compile.cpp main() -> setLuauFlagsDefault() verbatim.
        for (Luau::FValue<bool>* flag = Luau::FValue<bool>::list; flag; flag = flag->next) {
            if (std::strncmp(flag->name, "Luau", 4) == 0 && !Luau::isAnalysisFlagExperimental(flag->name)) {
                flag->value = true;
            }
        }
        saved_threshold = get_int_flag("LuauCompileInlineThreshold", 0);
        saved_missing = get_int_flag("RenoviceInlineMissingArgsConstant", 1);
        initialized = true;
    }
    default_inline_threshold = saved_threshold;
    default_missing_args_const = saved_missing;
}

inline std::string compile_inproc(const std::string& source, const std::string& name, std::string& err) {
    int default_threshold = 0;
    int default_missing = 1;
    ensure_defaults_initialized(default_threshold, default_missing);

    // Match main.cpp compile_luau() exact flag behavior:
    //   --fflags=RenoviceGroupNotTemplated=1,RenoviceNoConstantSwap=1[,RenoviceInlineGroupedOnly=1]
    //   [,LuauCompileInlineThreshold=<th >,RenoviceInlineMissingArgsConstant=<0|1>]
    set_int_flag("RenoviceGroupNotTemplated", 1);
    set_int_flag("RenoviceNoConstantSwap", 1);
    set_int_flag("RenoviceInlineGroupedOnly", std::getenv("RENOVICE_LUAU_INLINE_ANY") ? 0 : 1);
    if (const char* th = std::getenv("RENOVICE_LUAU_INLINE_THRESHOLD")) {
        set_int_flag("LuauCompileInlineThreshold", std::atoi(th));
        const char* mac = std::getenv("RENOVICE_LUAU_MISSING_ARGS_CONST");
        set_int_flag("RenoviceInlineMissingArgsConstant", mac ? std::atoi(mac) : 1);
    } else {
        set_int_flag("LuauCompileInlineThreshold", default_threshold);
        set_int_flag("RenoviceInlineMissingArgsConstant", default_missing);
    }

    Luau::CompileOptions opts = {};
    opts.debugLevel = 1;
    opts.typeInfoLevel = 0;
    if (!std::getenv("RENOVICE_LUAU_O1")) {
        const char* ctor = std::getenv("RENOVICE_VECTOR_CTOR");
        opts.optimizationLevel = 2;
        opts.vectorCtor = ctor ? ctor : "Vector3";
    } else {
        opts.optimizationLevel = 1;
    }

    try {
        Luau::BytecodeBuilder bcb;
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        Luau::ParseOptions parseOptions;
        Luau::ParseResult result = Luau::Parser::parse(source.c_str(), source.size(), names, allocator, parseOptions);
        if (!result.errors.empty()) {
            const auto& e0 = result.errors.front();
            err = name + "(" + std::to_string(e0.getLocation().begin.line + 1) + ","
                + std::to_string(e0.getLocation().begin.column + 1) + "): SyntaxError: " + e0.getMessage();
            return {};
        }
        Luau::compileOrThrow(bcb, result, names, opts);
        std::string bc = bcb.getBytecode();
        if (bc.empty()) {
            err = "empty bytecode (compile error?)";
        }
        return bc;
    } catch (const Luau::ParseErrors& e) {
        if (!e.getErrors().empty()) {
            const auto& e0 = e.getErrors().front();
            err = name + "(" + std::to_string(e0.getLocation().begin.line + 1) + ","
                + std::to_string(e0.getLocation().begin.column + 1) + "): SyntaxError: " + e0.getMessage();
        } else {
            err = "SyntaxError";
        }
        return {};
    } catch (const Luau::CompileError& e) {
        err = name + "(" + std::to_string(e.getLocation().begin.line + 1) + ","
            + std::to_string(e.getLocation().begin.column + 1) + "): CompileError: " + e.what();
        return {};
    } catch (const std::exception& e) {
        err = e.what();
        return {};
    }
}

} // namespace renovice_luau
#endif

