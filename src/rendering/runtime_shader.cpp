/// @file runtime_shader.cpp
/// @brief Custom SkSL RuntimeEffect / RuntimeShaderBuilder implementation using Nisaba.

#include "enki/rendering/runtime_shader.hpp"
#include "nisaba_interop.hpp"

#include <nisaba/gpu/runtime_effect.hpp>

#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#else
#include <GL/glew.h>
#endif

#include <cctype>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>

namespace enki {

namespace {

bool hasActiveGlContext() noexcept {
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    return glGetString(GL_VERSION) != nullptr;
#else
    return (glCreateShader != nullptr) && (glGetString(GL_VERSION) != nullptr);
#endif
}

std::unordered_set<std::string> parseUniformNames(std::string_view code) {
    std::unordered_set<std::string> names;
    size_t pos = 0;
    while (pos < code.size()) {
        size_t u = code.find("uniform", pos);
        if (u == std::string_view::npos) break;
        const bool start_ok = (u == 0) || (!std::isalnum(static_cast<unsigned char>(code[u - 1])) && code[u - 1] != '_');
        const size_t after = u + 7;
        const bool end_ok = (after < code.size()) && std::isspace(static_cast<unsigned char>(code[after]));
        if (!start_ok || !end_ok) {
            pos = after;
            continue;
        }
        size_t semi = code.find(';', after);
        if (semi == std::string_view::npos) break;
        // Extract the last identifier before ';' (or before '[')
        size_t i = semi;
        while (i > after && std::isspace(static_cast<unsigned char>(code[i - 1]))) --i;
        if (i > after && code[i - 1] == ']') {
            size_t lb = code.rfind('[', i - 1);
            if (lb != std::string_view::npos && lb > after) {
                i = lb;
                while (i > after && std::isspace(static_cast<unsigned char>(code[i - 1]))) --i;
            }
        }
        size_t id_end = i;
        while (i > after && (std::isalnum(static_cast<unsigned char>(code[i - 1])) || code[i - 1] == '_')) --i;
        if (id_end > i) {
            names.emplace(code.substr(i, id_end - i));
        }
        pos = semi + 1;
    }
    return names;
}

class NisabaRuntimeShaderWrapper : public Shader {
public:
    explicit NisabaRuntimeShaderWrapper(std::shared_ptr<nisaba::gpu::Shader> shader) {
        handle_.is_custom = true;
        handle_.custom_shader = std::move(shader);
    }
    void* getNativeHandle() const override {
        return const_cast<detail::NisabaShaderHandle*>(&handle_);
    }

private:
    detail::NisabaShaderHandle handle_;
};

std::shared_ptr<Shader> wrapShader(std::shared_ptr<nisaba::gpu::Shader> shader) {
    if (!shader) {
        return nullptr;
    }
    return std::make_shared<NisabaRuntimeShaderWrapper>(std::move(shader));
}

} // namespace

struct RuntimeEffect::Impl {
    std::shared_ptr<nisaba::gpu::RuntimeEffect> effect;
    std::string source_code;
    std::unordered_set<std::string> parsed_uniforms;
    bool compile_attempted = false;

    std::shared_ptr<nisaba::gpu::RuntimeEffect> ensureCompiled(std::string* error_out = nullptr) {
        if (effect) return effect;
        if (compile_attempted || !hasActiveGlContext()) {
            return nullptr;
        }
        compile_attempted = true;
        auto res = nisaba::gpu::RuntimeEffect::MakeForShader(source_code);
        if (!res.effect) {
            if (error_out) {
                *error_out = res.errorText;
            }
            return nullptr;
        }
        effect = std::move(res.effect);
        return effect;
    }
};

RuntimeEffect::RuntimeEffect(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RuntimeEffect::~RuntimeEffect() = default;

std::shared_ptr<RuntimeEffect> RuntimeEffect::compile(std::string_view code, std::string* error_out) {
    if (code.empty() || code.find("main") == std::string_view::npos) {
        if (error_out) {
            *error_out = "SkSL shader source is empty or missing main()";
        }
        return nullptr;
    }

    auto impl = std::make_unique<Impl>();
    impl->source_code = std::string(code);
    impl->parsed_uniforms = parseUniformNames(code);

    if (hasActiveGlContext()) {
        if (!impl->ensureCompiled(error_out)) {
            return nullptr;
        }
    }

    return std::shared_ptr<RuntimeEffect>(new RuntimeEffect(std::move(impl)));
}

bool RuntimeEffect::hasUniform(std::string_view name) const {
    if (!impl_) {
        return false;
    }
    std::string key(name);
    if (impl_->effect) {
        return impl_->effect->findUniform(key.c_str()) != nullptr;
    }
    return impl_->parsed_uniforms.find(key) != impl_->parsed_uniforms.end();
}

std::shared_ptr<Shader> RuntimeEffect::makeShader(const void* uniform_data, size_t data_size) const {
    if (!impl_) {
        return nullptr;
    }
    auto eff = impl_->ensureCompiled();
    if (!eff) {
        return nullptr;
    }
    std::span<const uint8_t> data_span;
    if (uniform_data && data_size > 0) {
        data_span = std::span<const uint8_t>(static_cast<const uint8_t*>(uniform_data), data_size);
    }
    return wrapShader(eff->make_shader(data_span, {}, nullptr));
}

std::shared_ptr<Shader> RuntimeEffect::makeShader(const void* uniform_data, size_t data_size, float tx, float ty) const {
    if (!impl_) {
        return nullptr;
    }
    auto eff = impl_->ensureCompiled();
    if (!eff) {
        return nullptr;
    }
    std::span<const uint8_t> data_span;
    if (uniform_data && data_size > 0) {
        data_span = std::span<const uint8_t>(static_cast<const uint8_t*>(uniform_data), data_size);
    }
    if (tx != 0.0f || ty != 0.0f) {
        nisaba::gpu::Transform2D local_mat(nisaba::Transform::from_translate(tx, ty));
        return wrapShader(eff->make_shader(data_span, {}, &local_mat));
    }
    return wrapShader(eff->make_shader(data_span, {}, nullptr));
}

void* RuntimeEffect::getNativeHandle() const {
    if (!impl_) return nullptr;
    (void)impl_->ensureCompiled();
    return impl_->effect ? &impl_->effect : nullptr;
}

struct RuntimeShaderBuilder::Impl {
    std::shared_ptr<RuntimeEffect> effect;
    std::unique_ptr<nisaba::gpu::RuntimeShaderBuilder> builder;
};

RuntimeShaderBuilder::RuntimeShaderBuilder(const std::shared_ptr<RuntimeEffect>& effect)
    : impl_(std::make_unique<Impl>()) {
    impl_->effect = effect;
    if (effect && effect->getNativeHandle()) {
        auto* sp = static_cast<std::shared_ptr<nisaba::gpu::RuntimeEffect>*>(effect->getNativeHandle());
        if (sp && *sp) {
            impl_->builder = std::make_unique<nisaba::gpu::RuntimeShaderBuilder>(*sp);
        }
    }
}

RuntimeShaderBuilder::~RuntimeShaderBuilder() = default;

bool RuntimeShaderBuilder::setUniform(std::string_view name, float value) {
    if (!impl_ || !impl_->builder || !impl_->effect || !impl_->effect->hasUniform(name)) {
        return false;
    }
    std::string key(name);
    impl_->builder->uniform(key.c_str()) = value;
    return true;
}

bool RuntimeShaderBuilder::setUniform(std::string_view name, float v0, float v1) {
    float values[2] = {v0, v1};
    return setUniform(name, values, 2);
}

bool RuntimeShaderBuilder::setUniform(std::string_view name, const float* values, size_t count) {
    if (!impl_ || !impl_->builder || !impl_->effect || !values || count == 0 || !impl_->effect->hasUniform(name)) {
        return false;
    }
    std::string key(name);
    impl_->builder->uniform(key.c_str()).set(values, static_cast<int>(count));
    return true;
}

std::shared_ptr<Shader> RuntimeShaderBuilder::makeShader() const {
    if (!impl_ || !impl_->builder) {
        return nullptr;
    }
    return wrapShader(impl_->builder->makeShader(static_cast<const nisaba::gpu::Transform2D*>(nullptr)));
}

std::shared_ptr<Shader> RuntimeShaderBuilder::makeShader(float tx, float ty) const {
    if (!impl_ || !impl_->builder) {
        return nullptr;
    }
    nisaba::Transform local_matrix = nisaba::Transform::from_translate(tx, ty);
    return wrapShader(impl_->builder->makeShader(&local_matrix));
}

} // namespace enki
