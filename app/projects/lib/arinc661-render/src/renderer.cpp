#include "arinc661/render/renderer.h"

#include <algorithm>
#include <cstring>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "arinc661/core/logging.h"
#include "painter.h"
#include "shapes.h"

namespace arinc661::render {

namespace {

// GLSL 330 core: the projection maps layer units (origin top-left, y down) to clip space.
constexpr const char* kFlatVert = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aColor;
uniform mat4 uProjection;
out vec4 vColor;
void main() { vColor = aColor; gl_Position = uProjection * vec4(aPos, 0.0, 1.0); })";

constexpr const char* kFlatFrag = R"(#version 330 core
in vec4 vColor;
out vec4 fragColor;
void main() { fragColor = vColor; })";

constexpr const char* kTexturedVert = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
uniform mat4 uProjection;
out vec2 vUv;
void main() { vUv = aUv; gl_Position = uProjection * vec4(aPos, 0.0, 1.0); })";

constexpr const char* kTexturedFrag = R"(#version 330 core
in vec2 vUv;
out vec4 fragColor;
uniform sampler2D uTexture;
uniform vec4 uTint;
void main() { fragColor = texture(uTexture, vUv) * uTint; })";

struct Program {
    std::uint32_t id{0};
    std::int32_t projection{-1};
    std::int32_t tint{-1};
    std::int32_t texture{-1};
};

struct TexVertex {
    float x{0};
    float y{0};
    float u{0};
    float v{0};
};

std::uint32_t compileShader(GladGLContext& gl, GLenum type, const char* source, std::string& error)
{
    const std::uint32_t shader = gl.CreateShader(type);
    const char* sources[1] = {source};
    gl.ShaderSource(shader, 1, sources, nullptr);
    gl.CompileShader(shader);
    GLint ok = 0;
    gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log[2048];
        std::memset(log, 0, sizeof(log));
        gl.GetShaderInfoLog(shader, sizeof(log) - 1, nullptr, log);
        error = "shader compilation failed: " + std::string(log);
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

Program linkProgram(GladGLContext& gl, const char* vertexSource, const char* fragmentSource, std::string& error)
{
    Program program;
    const std::uint32_t vs = compileShader(gl, GL_VERTEX_SHADER, vertexSource, error);
    if (vs == 0) return program;
    const std::uint32_t fs = compileShader(gl, GL_FRAGMENT_SHADER, fragmentSource, error);
    if (fs == 0) {
        gl.DeleteShader(vs);
        return program;
    }
    program.id = gl.CreateProgram();
    gl.AttachShader(program.id, vs);
    gl.AttachShader(program.id, fs);
    gl.LinkProgram(program.id);
    gl.DeleteShader(vs);
    gl.DeleteShader(fs);
    GLint ok = 0;
    gl.GetProgramiv(program.id, GL_LINK_STATUS, &ok);
    if (ok == 0) {
        char log[2048];
        std::memset(log, 0, sizeof(log));
        gl.GetProgramInfoLog(program.id, sizeof(log) - 1, nullptr, log);
        error = "program link failed: " + std::string(log);
        gl.DeleteProgram(program.id);
        program.id = 0;
        return program;
    }
    program.projection = gl.GetUniformLocation(program.id, "uProjection");
    program.tint = gl.GetUniformLocation(program.id, "uTint");
    program.texture = gl.GetUniformLocation(program.id, "uTexture");
    return program;
}

} // namespace

class RendererImpl {
public:
    RendererImpl(const CdsDefinition& definition, TextRasterizer& textRasterizer, ImageLoader& imageLoader)
        : def(definition), text(textRasterizer), images(imageLoader)
    {
    }

    const CdsDefinition& def;
    TextRasterizer& text;
    ImageLoader& images;
    TextureCache textures;
    Program flat;
    Program textured;
    std::uint32_t flatVao{0};
    std::uint32_t flatVbo{0};
    std::uint32_t flatEbo{0};
    std::uint32_t texVao{0};
    std::uint32_t texVbo{0};
    bool ready{false};

    // frame state
    GladGLContext* gl{nullptr};
    LayerViewport viewport;
    float unitsPerPixel{1.0F};
    std::vector<TexVertex> texVertices;

    /// Draws the accumulated geometry and sprites, then clears them.
    void flush(MeshBuilder& mesh, std::vector<Sprite>& sprites);
    void applyClip(const ClipRect& clip);
};

void RendererImpl::flush(MeshBuilder& mesh, std::vector<Sprite>& sprites)
{
    GladGLContext& g = *gl;
    if (!mesh.empty()) {
        g.UseProgram(flat.id);
        g.BindVertexArray(flatVao);
        g.BindBuffer(GL_ARRAY_BUFFER, flatVbo);
        g.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.vertexCount() * sizeof(Vertex)),
                     mesh.vertices().data(), GL_STREAM_DRAW);
        g.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, flatEbo);
        g.BufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.indexCount() * sizeof(std::uint32_t)),
                     mesh.indices().data(), GL_STREAM_DRAW);
        g.DrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indexCount()), GL_UNSIGNED_INT, nullptr);
    }
    if (!sprites.empty()) {
        std::stable_sort(sprites.begin(), sprites.end(),
                         [](const Sprite& a, const Sprite& b) { return a.texture < b.texture; });
        g.UseProgram(textured.id);
        g.BindVertexArray(texVao);
        g.BindBuffer(GL_ARRAY_BUFFER, texVbo);
        g.ActiveTexture(GL_TEXTURE0);
        for (std::size_t start = 0; start < sprites.size();) {
            std::size_t end = start;
            while (end < sprites.size() && sprites[end].texture == sprites[start].texture) ++end;
            g.BindTexture(GL_TEXTURE_2D, sprites[start].texture);
            texVertices.clear();
            for (std::size_t i = start; i < end; ++i) {
                const Sprite& s = sprites[i];
                // two triangles: 0-1-2 and 0-2-3
                const int order[6] = {0, 1, 2, 0, 2, 3};
                for (const int k : order) {
                    texVertices.push_back(TexVertex{s.pos[k].x, s.pos[k].y, s.uv[k].x, s.uv[k].y});
                }
                const auto tint = s.tint.rgba();
                g.Uniform4f(textured.tint, tint[0], tint[1], tint[2], tint[3]);
            }
            g.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(texVertices.size() * sizeof(TexVertex)),
                         texVertices.data(), GL_STREAM_DRAW);
            g.DrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(texVertices.size()));
            start = end;
        }
    }
    mesh.clear();
    sprites.clear();
}

void RendererImpl::applyClip(const ClipRect& clip)
{
    GladGLContext& g = *gl;
    if (clip.empty()) {
        // no container clip: limit drawing to the layer's viewport
        g.Scissor(viewport.x, viewport.canvasHeight - (viewport.y + viewport.height), viewport.width, viewport.height);
        return;
    }
    const int x = viewport.x + static_cast<int>((clip.x - viewport.originX) / unitsPerPixel);
    const int y = viewport.y + static_cast<int>((clip.y - viewport.originY) / unitsPerPixel);
    const int w = static_cast<int>(clip.w / unitsPerPixel);
    const int h = static_cast<int>(clip.h / unitsPerPixel);
    g.Scissor(x, viewport.canvasHeight - (y + h), std::max(w, 0), std::max(h, 0));
}

// ---------------------------------------------------------------------------
// Renderer
// ---------------------------------------------------------------------------

Renderer::Renderer(const CdsDefinition& def, TextRasterizer& text, ImageLoader& images)
    : impl_(std::make_unique<RendererImpl>(def, text, images))
{
}

Renderer::~Renderer()
{
    // GPU objects must have been released by shutdown(); nothing can be done
    // here without a current context.
}

bool Renderer::initialize(GladGLContext& gl, std::string& error)
{
    RendererImpl& impl = *impl_;
    if (impl.ready) return true;
    impl.flat = linkProgram(gl, kFlatVert, kFlatFrag, error);
    if (impl.flat.id == 0) return false;
    impl.textured = linkProgram(gl, kTexturedVert, kTexturedFrag, error);
    if (impl.textured.id == 0) {
        gl.DeleteProgram(impl.flat.id);
        return false;
    }

    gl.GenVertexArrays(1, &impl.flatVao);
    gl.BindVertexArray(impl.flatVao);
    gl.GenBuffers(1, &impl.flatVbo);
    gl.BindBuffer(GL_ARRAY_BUFFER, impl.flatVbo);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(Vertex)),
                           static_cast<const void*>(nullptr));
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(Vertex)),
                           reinterpret_cast<const void*>(2 * sizeof(float)));
    gl.GenBuffers(1, &impl.flatEbo);
    gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, impl.flatEbo);

    gl.GenVertexArrays(1, &impl.texVao);
    gl.BindVertexArray(impl.texVao);
    gl.GenBuffers(1, &impl.texVbo);
    gl.BindBuffer(GL_ARRAY_BUFFER, impl.texVbo);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(TexVertex)),
                           static_cast<const void*>(nullptr));
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(TexVertex)),
                           reinterpret_cast<const void*>(2 * sizeof(float)));
    gl.BindVertexArray(0);

    impl.ready = true;
    log::get(log::render)->info("renderer initialised: OpenGL {}", reinterpret_cast<const char*>(gl.GetString(GL_VERSION)));
    return true;
}

void Renderer::shutdown(GladGLContext& gl)
{
    RendererImpl& impl = *impl_;
    if (!impl.ready) return;
    impl.textures.destroy(gl);
    if (impl.flatVao != 0) gl.DeleteVertexArrays(1, &impl.flatVao);
    if (impl.flatVbo != 0) gl.DeleteBuffers(1, &impl.flatVbo);
    if (impl.flatEbo != 0) gl.DeleteBuffers(1, &impl.flatEbo);
    if (impl.texVao != 0) gl.DeleteVertexArrays(1, &impl.texVao);
    if (impl.texVbo != 0) gl.DeleteBuffers(1, &impl.texVbo);
    if (impl.flat.id != 0) gl.DeleteProgram(impl.flat.id);
    if (impl.textured.id != 0) gl.DeleteProgram(impl.textured.id);
    impl.flatVao = impl.flatVbo = impl.flatEbo = impl.texVao = impl.texVbo = 0;
    impl.flat = Program{};
    impl.textured = Program{};
    impl.ready = false;
}

void Renderer::clearTextCache(GladGLContext& gl)
{
    impl_->textures.clearText(gl);
}

void Renderer::pixelToLayer(const Layer& layer, const LayerViewport& viewport, int px, int py, double& x, double& y)
{
    const double unitsWidth = viewport.unitsWidth > 0.0 ? viewport.unitsWidth : static_cast<double>(layer.width);
    const double unitsHeight = viewport.unitsHeight > 0.0 ? viewport.unitsHeight : static_cast<double>(layer.height);
    x = viewport.originX + (viewport.width > 0 ? static_cast<double>(px) * unitsWidth / viewport.width : 0.0);
    y = viewport.originY + (viewport.height > 0 ? static_cast<double>(py) * unitsHeight / viewport.height : 0.0);
}

void Renderer::renderLayer(GladGLContext& gl, const Layer& layer, const LayerViewport& viewport,
                           const CdsRuntime* runtime, const RenderOptions& options)
{
    RendererImpl& impl = *impl_;
    if (!impl.ready || viewport.empty()) return;

    impl.gl = &gl;
    impl.viewport = viewport;
    const double unitsWidth = viewport.unitsWidth > 0.0 ? viewport.unitsWidth : static_cast<double>(layer.width);
    const double unitsHeight = viewport.unitsHeight > 0.0 ? viewport.unitsHeight : static_cast<double>(layer.height);
    impl.unitsPerPixel = static_cast<float>(unitsWidth / viewport.width);

    const int glY = viewport.canvasHeight - (viewport.y + viewport.height);
    gl.Enable(GL_BLEND);
    gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl.Disable(GL_DEPTH_TEST);
    gl.Disable(GL_CULL_FACE);
    gl.Enable(GL_SCISSOR_TEST);
    gl.Scissor(viewport.x, glY, viewport.width, viewport.height);
    gl.Viewport(viewport.x, glY, viewport.width, viewport.height);
    const auto bg = options.background.rgba();
    gl.ClearColor(bg[0], bg[1], bg[2], bg[3]);
    gl.Clear(GL_COLOR_BUFFER_BIT);

    // layer units -> clip space (y flipped: ARINC origin is the top-left corner);
    // the part of the layer the viewport shows (the whole layer by default)
    const glm::mat4 projection = glm::ortho(static_cast<float>(viewport.originX), static_cast<float>(viewport.originX + unitsWidth),
                                            static_cast<float>(viewport.originY + unitsHeight), static_cast<float>(viewport.originY));
    gl.UseProgram(impl.flat.id);
    gl.UniformMatrix4fv(impl.flat.projection, 1, GL_FALSE, glm::value_ptr(projection));
    gl.UseProgram(impl.textured.id);
    gl.UniformMatrix4fv(impl.textured.projection, 1, GL_FALSE, glm::value_ptr(projection));
    gl.Uniform1i(impl.textured.texture, 0);

    PaintContext cx{impl.def, impl.text, impl.textures, impl.images, options, runtime, layer};
    cx.gl = &gl;
    cx.unitsPerPixel = impl.unitsPerPixel;
    cx.flush = [&impl, &cx] { impl.flush(cx.mesh, cx.sprites); };
    cx.applyClip = [&impl](const ClipRect& c) { impl.applyClip(c); };

    if (options.showGrid) {
        const auto step = static_cast<float>(layer.width / 10); // 1000 units on a 10000-wide layer
        const auto w = static_cast<float>(layer.width);
        const auto h = static_cast<float>(layer.height);
        for (int i = 1; i < 10; ++i) {
            cx.mesh.line(step * static_cast<float>(i), 0.0F, step * static_cast<float>(i), h, 4.0F * impl.unitsPerPixel, options.gridColor);
            cx.mesh.line(0.0F, step * static_cast<float>(i), w, step * static_cast<float>(i), 4.0F * impl.unitsPerPixel, options.gridColor);
        }
    }

    for (const auto& widget : layer.widgets) {
        paintWidget(widget, cx, 0.0F, 0.0F);
    }
    impl.flush(cx.mesh, cx.sprites);

    // leave the context as found
    gl.Disable(GL_SCISSOR_TEST);
    gl.Disable(GL_BLEND);
    gl.BindVertexArray(0);
    gl.UseProgram(0);
    impl.gl = nullptr;
}

} // namespace arinc661::render
