/*
    This file is part of Magnum.

    Copyright © 2010, 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018, 2019,
                2020, 2021, 2022, 2023, 2024, 2025, 2026
              Vladimír Vondruš <mosra@centrum.cz>

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included
    in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
    THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.
*/

#include <Corrade/Containers/Iterable.h>
#include <Corrade/Containers/Reference.h>
#include <Corrade/Containers/String.h>
#include <Corrade/Containers/StringIterable.h>
#include <Corrade/Containers/Triple.h>
#include <Corrade/TestSuite/Compare/Numeric.h>
#include <Corrade/Utility/Format.h>

#include "Magnum/Image.h"
#include "Magnum/GL/AbstractShaderProgram.h"
#include "Magnum/GL/Buffer.h"
#include "Magnum/GL/Context.h"
#include "Magnum/GL/Extensions.h"
#include "Magnum/GL/Framebuffer.h"
#include "Magnum/GL/Mesh.h"
#include "Magnum/GL/MeshView.h"
#include "Magnum/GL/OpenGLTester.h"
#include "Magnum/GL/PixelFormat.h"
#include "Magnum/GL/PrimitiveQuery.h"
#include "Magnum/GL/SampleQuery.h"
#include "Magnum/GL/Renderbuffer.h"
#include "Magnum/GL/RenderbufferFormat.h"
#include "Magnum/GL/Shader.h"
#include "Magnum/GL/TransformFeedback.h"
#include "Magnum/Math/Vector2.h"

namespace Magnum { namespace GL { namespace Test { namespace {

struct TransformFeedbackGLTest: OpenGLTester {
    explicit TransformFeedbackGLTest();

    void construct();
    void constructMove();

    void release();
    void wrap();
    void wrapCreateIfNotAlready();
    void resetStateTrackerOnDeletion();

    #ifndef MAGNUM_TARGET_WEBGL
    void label();
    #endif

    void attachBase();
    void attachRange();
    void attachBases();
    void attachRanges();

    #ifndef MAGNUM_TARGET_GLES
    void interleaved();

    void draw();
    #endif
};

const struct {
    const char* name;
    bool release;
} ResetStateTrackerOnDeletionData[]{
    {"destruct", false},
    {"release", true}
};

#ifndef MAGNUM_TARGET_GLES
using namespace Containers::Literals;

const struct {
    const char* name;
    Containers::StringView output1Name;
    Containers::StringView glSkipComponents1Name;
    Containers::StringView output2Name;
} InterleavedData[]{
    {"",
        "output1"_s,
        "gl_SkipComponents1"_s,
        "output2"_s},
    {"non-null-terminated strings",
        "output1!"_s.exceptSuffix(1),
        "gl_SkipComponents1!"_s.exceptSuffix(1),
        "output2!"_s.exceptSuffix(1)},
    #ifdef CORRADE_TARGET_WINDOWS
    /* Testing the "nv-windows-dangling-transform-feedback-varying-names"
       bug / workaround. "output1" alone *is* a global string, however a
       StringView created from it doesn't know that and so it should get copied
       to a local, null-terminated String first. Without the workaround present
       this case would do the right thing as well tho (but the above not) --
       the driver assumes the string is global (which it is), while StringView
       assumes the driver doesn't need a global string so it doesn't do
       anything extra. */
    {"non-global strings",
        "output1",
        "gl_SkipComponents1",
        "output2"},
    #endif
};

const struct {
    const char* name;
    UnsignedInt stream;
    Int instances;
    UnsignedInt countStream0;
    UnsignedInt countStreamN;
    UnsignedInt countDraw;
    bool meshView;
} DrawData[]{
    {"basic", 0, 1, 6, 6, 6, false},
    {"basic, mesh view", 0, 1, 6, 6, 6, true},
    {"instanced", 0, 5, 6, 6, 30, false},
    {"instanced, mesh view", 0, 5, 6, 6, 30, true},
    {"stream", 1, 1, 0, 6, 6, false},
    {"stream, mesh view", 1, 1, 0, 6, 6, true},
    {"streamInstanced", 1, 5, 0, 6, 30, false},
    {"streamInstanced, mesh view", 1, 5, 0, 6, 30, true}
};
#endif

TransformFeedbackGLTest::TransformFeedbackGLTest() {
    addTests({&TransformFeedbackGLTest::construct,
              &TransformFeedbackGLTest::constructMove,

              &TransformFeedbackGLTest::release,
              &TransformFeedbackGLTest::wrap,
              &TransformFeedbackGLTest::wrapCreateIfNotAlready});

    addInstancedTests({&TransformFeedbackGLTest::resetStateTrackerOnDeletion},
        Containers::arraySize(ResetStateTrackerOnDeletionData));

    addTests({
              #ifndef MAGNUM_TARGET_WEBGL
              &TransformFeedbackGLTest::label,
              #endif

              &TransformFeedbackGLTest::attachBase,
              &TransformFeedbackGLTest::attachRange,
              &TransformFeedbackGLTest::attachBases,
              &TransformFeedbackGLTest::attachRanges});

    #ifndef MAGNUM_TARGET_GLES
    addInstancedTests({&TransformFeedbackGLTest::interleaved},
        Containers::arraySize(InterleavedData));

    addInstancedTests({&TransformFeedbackGLTest::draw},
        Containers::arraySize(DrawData));
    #endif
}

#ifndef MAGNUM_TARGET_WEBGL
using namespace Containers::Literals;
#endif

void TransformFeedbackGLTest::construct() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    {
        TransformFeedback feedback;

        MAGNUM_VERIFY_NO_GL_ERROR();
        CORRADE_VERIFY(feedback.id() > 0);
        CORRADE_COMPARE_AS(feedback.flags(),
            ObjectFlag::DeleteOnDestruction,
            TestSuite::Compare::GreaterOrEqual);
    }

    MAGNUM_VERIFY_NO_GL_ERROR();
}

void TransformFeedbackGLTest::constructMove() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    TransformFeedback a;
    const Int id = a.id();

    MAGNUM_VERIFY_NO_GL_ERROR();
    CORRADE_VERIFY(id > 0);

    TransformFeedback b{Utility::move(a)};

    CORRADE_COMPARE(a.id(), 0);
    CORRADE_COMPARE(b.id(), id);

    TransformFeedback c;
    const Int cId = c.id();
    c = Utility::move(b);

    MAGNUM_VERIFY_NO_GL_ERROR();
    CORRADE_VERIFY(cId > 0);
    CORRADE_COMPARE(b.id(), cId);
    CORRADE_COMPARE(c.id(), id);

    CORRADE_VERIFY(std::is_nothrow_move_constructible<TransformFeedback>::value);
    CORRADE_VERIFY(std::is_nothrow_move_assignable<TransformFeedback>::value);
}

void TransformFeedbackGLTest::release() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    /* Create an object */
    TransformFeedback a;

    /* Release should reset the internal ID */
    GLuint id = a.id();
    CORRADE_VERIFY(a.id() != 0);
    CORRADE_COMPARE(a.release(), id);
    CORRADE_COMPARE(a.id(), 0);

    /* Delete the now-released object to avoid a leak */
    glDeleteTransformFeedbacks(1, &id);

    MAGNUM_VERIFY_NO_GL_ERROR();
}

void TransformFeedbackGLTest::wrap() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    GLuint id;
    glGenTransformFeedbacks(1, &id);

    /* Releasing won't delete anything */
    {
        auto feedback = TransformFeedback::wrap(id, ObjectFlag::DeleteOnDestruction);
        CORRADE_COMPARE(feedback.release(), id);
    }

    /* ...so we can wrap it again */
    TransformFeedback::wrap(id);
    glDeleteTransformFeedbacks(1, &id);

    MAGNUM_VERIFY_NO_GL_ERROR();
}

void TransformFeedbackGLTest::wrapCreateIfNotAlready() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::framebuffer_object>())
        CORRADE_SKIP(Extensions::ARB::framebuffer_object::string() << "is not supported.");
    #endif

    Buffer buffer{Buffer::TargetHint::Array};

    /* Make an object and ensure it's created */
    TransformFeedback xfb;
    xfb.attachBuffer(0, buffer);
    MAGNUM_VERIFY_NO_GL_ERROR();
    CORRADE_COMPARE(xfb.flags(), ObjectFlag::Created|ObjectFlag::DeleteOnDestruction);

    /* Wrap into another object without ObjectFlag::Created being set, which is
       a common usage pattern to make non-owning references. Then calling an
       API that internally does createIfNotAlready() shouldn't assert just
       because Created isn't set but the object is bound, instead it should
       just mark it as such when it discovers it. Here the "already bound" case
       only happens if GL_ARB_direct_state_access is disabled. */
    TransformFeedback wrapped = TransformFeedback::wrap(xfb.id());
    CORRADE_COMPARE(wrapped.flags(), ObjectFlags{});

    #ifndef MAGNUM_TARGET_WEBGL
    wrapped.label();
    MAGNUM_VERIFY_NO_GL_ERROR();
    CORRADE_COMPARE(wrapped.flags(), ObjectFlag::Created);
    #else
    CORRADE_SKIP("No API that would call createIfNotAlready() on WebGL, can't test.");
    #endif
}

void TransformFeedbackGLTest::resetStateTrackerOnDeletion() {
    auto&& data = ResetStateTrackerOnDeletionData[testCaseInstanceId()];
    setTestCaseDescription(data.name);

    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    Buffer buffer{Buffer::TargetHint::TransformFeedback, {nullptr, 2*sizeof(Vector2)}};

    /* Create an object and call a function on it to bind it, unless DSA is
       used */
    TransformFeedback a;
    a.attachBuffer(0, buffer);

    /* Either destruct or release() and delete the object without the state
       tracker knowing */
    GLuint id = a.id();
    if(data.release) {
        CORRADE_COMPARE(a.release(), id);
        glDeleteTransformFeedbacks(1, &id);
    } else {
        a = TransformFeedback{NoCreate};
    }

    /* This should reset the binding */
    GLint binding;
    glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING, &binding);
    CORRADE_COMPARE(binding, 0);

    #ifndef MAGNUM_TARGET_GLES
    if(Context::current().isExtensionSupported<Extensions::ARB::direct_state_access>())
        CORRADE_SKIP(Extensions::ARB::direct_state_access::string() << "is supported, can't test.");
    #endif

    /* This should ideally reuse the same ID */
    TransformFeedback b;
    if(b.id() != id)
        CORRADE_SKIP("Object IDs aren't reused upon deletion (" << Debug::nospace << id << "vs" << b.id() << Debug::nospace << "), can't test.");

    /* Calling a setter without DSA should now rebind the same ID even though
       the same ID was known to the state tracker before. However, the original
       EXT_transform_feedback extension doesn't have a concept of transform
       feedback objects, so attaching a transform feedback buffer even without
       any object bound is legal so this *doesn't* cause a GL error. */
    b.attachBuffer(0, buffer);
    MAGNUM_VERIFY_NO_GL_ERROR();

    /* Because the above will not result in an error, verify that the ID was
       actually bound */
    glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING, &binding);
    CORRADE_COMPARE(binding, id);
}

#ifndef MAGNUM_TARGET_WEBGL
void TransformFeedbackGLTest::label() {
    /* No-Op version is tested in AbstractObjectGLTest */
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif
    if(!Context::current().isExtensionSupported<Extensions::KHR::debug>() &&
       !Context::current().isExtensionSupported<Extensions::EXT::debug_label>())
        CORRADE_SKIP("Required extension is not available");

    TransformFeedback feedback;
    CORRADE_COMPARE(feedback.label(), "");
    {
        #ifdef MAGNUM_TARGET_GLES
        CORRADE_EXPECT_FAIL_IF(Context::current().detectedDriver() & Context::DetectedDriver::NVidia &&
                              !Context::current().isExtensionSupported<Extensions::KHR::debug>(),
            "NVidia 387.34 ES3.2 complains that GL_TRANSFORM_FEEDBACK can't be used with glGetObjectLabelEXT().");
        #endif
        MAGNUM_VERIFY_NO_GL_ERROR();
    }

    /* Test the string size gets correctly used, instead of relying on null
       termination */
    feedback.setLabel("MyXfb!"_s.exceptSuffix(1));
    {
        #ifdef MAGNUM_TARGET_GLES
        CORRADE_EXPECT_FAIL_IF(Context::current().detectedDriver() & Context::DetectedDriver::NVidia &&
                              !Context::current().isExtensionSupported<Extensions::KHR::debug>(),
            "NVidia 387.34 ES3.2 complains that GL_TRANSFORM_FEEDBACK can't be used with glGetObjectLabelEXT().");
        #endif
        MAGNUM_VERIFY_NO_GL_ERROR();

        CORRADE_COMPARE(feedback.label(), "MyXfb");
        /* Here it's *essential* to check for errors again to flush the error
           state in case of the XFAIL */
        MAGNUM_VERIFY_NO_GL_ERROR();
    }
}
#endif

constexpr const Vector2 inputData[] = {
    {0.0f, 0.0f},
    {-1.0f, 1.0f}
};

struct XfbShader: AbstractShaderProgram {
    typedef Attribute<0, Vector2> Input;

    explicit XfbShader();
};

XfbShader::XfbShader() {
    #ifndef MAGNUM_TARGET_GLES
    Shader vert(
        #ifndef CORRADE_TARGET_APPLE
        Version::GL300
        #else
        Version::GL310
        #endif
        , Shader::Type::Vertex);
    #else
    Shader vert(Version::GLES300, Shader::Type::Vertex);
    Shader frag(Version::GLES300, Shader::Type::Fragment);
    #endif
    CORRADE_INTERNAL_ASSERT_OUTPUT(vert.addSource(
        "in mediump vec2 inputData;\n"
        "out mediump vec2 outputData;\n"
        "void main() {\n"
        "    outputData = inputData + vec2(1.0, -1.0);\n"
        /* Mesa drivers complain that vertex shader doesn't write to
           gl_Position otherwise */
        "    gl_Position = vec4(1.0);\n"
        "}\n").compile());
    #ifndef MAGNUM_TARGET_GLES
    attachShader(vert);
    #else
    /* ES for some reason needs both vertex and fragment shader */
    CORRADE_INTERNAL_ASSERT_OUTPUT(frag.addSource("void main() {}\n").compile());
    attachShaders({vert, frag});
    #endif
    bindAttributeLocation(Input::Location, "inputData");
    /* Non-null-terminated strings tested in interleaved() */
    setTransformFeedbackOutputs({"outputData"}, TransformFeedbackBufferMode::SeparateAttributes);
    CORRADE_INTERNAL_ASSERT_OUTPUT(link());
}

void TransformFeedbackGLTest::attachBase() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    /* Bind some FB to avoid errors on contexts w/o default FB */
    Renderbuffer color;
    color.setStorage(RenderbufferFormat::RGBA8, Vector2i{32});
    Framebuffer fb{{{}, Vector2i{32}}};
    fb.attachRenderbuffer(Framebuffer::ColorAttachment{0}, color)
      .bind();

    XfbShader shader;

    Buffer input{Buffer::TargetHint::Array};
    input.setData(inputData, BufferUsage::StaticDraw);
    Buffer output{Buffer::TargetHint::TransformFeedback};
    output.setData({nullptr, 2*sizeof(Vector2)}, BufferUsage::StaticRead);

    Mesh mesh;
    mesh.setPrimitive(MeshPrimitive::Points)
        .addVertexBuffer(input, 0, XfbShader::Input{})
        .setCount(2);

    TransformFeedback feedback;
    feedback.attachBuffer(0, output);

    MAGNUM_VERIFY_NO_GL_ERROR();

    Renderer::enable(Renderer::Feature::RasterizerDiscard);
    feedback.begin(shader, TransformFeedback::PrimitiveMode::Points);
    shader.draw(mesh);
    feedback.end();

    MAGNUM_VERIFY_NO_GL_ERROR();

    #ifdef MAGNUM_TARGET_WEBGL
    CORRADE_SKIP("Can't map buffers on WebGL.");
    #else
    auto data = Containers::arrayCast<const Vector2>(output.mapRead(0, 2*sizeof(Vector2)));
    CORRADE_COMPARE(data[0], Vector2(1.0f, -1.0f));
    CORRADE_COMPARE(data[1], Vector2(0.0f, 0.0f));
    output.unmap();
    #endif
}

void TransformFeedbackGLTest::attachRange() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    /* Bind some FB to avoid errors on contexts w/o default FB */
    Renderbuffer color;
    color.setStorage(RenderbufferFormat::RGBA8, Vector2i{32});
    Framebuffer fb{{{}, Vector2i{32}}};
    fb.attachRenderbuffer(Framebuffer::ColorAttachment{0}, color)
      .bind();

    XfbShader shader;

    Buffer input{Buffer::TargetHint::Array};
    input.setData(inputData, BufferUsage::StaticDraw);
    Buffer output{Buffer::TargetHint::TransformFeedback};
    output.setData({nullptr, 512 + 2*sizeof(Vector2)}, BufferUsage::StaticRead);

    Mesh mesh;
    mesh.setPrimitive(MeshPrimitive::Points)
        .addVertexBuffer(input, 0, XfbShader::Input{})
        .setCount(2);

    TransformFeedback feedback;
    feedback.attachBuffer(0, output, 256, 2*sizeof(Vector2));

    MAGNUM_VERIFY_NO_GL_ERROR();

    Renderer::enable(Renderer::Feature::RasterizerDiscard);
    feedback.begin(shader, TransformFeedback::PrimitiveMode::Points);
    shader.draw(mesh);
    feedback.end();

    MAGNUM_VERIFY_NO_GL_ERROR();

    #ifdef MAGNUM_TARGET_WEBGL
    CORRADE_SKIP("Can't map buffers on WebGL.");
    #else
    auto data = Containers::arrayCast<const Vector2>(output.mapRead(256, 2*sizeof(Vector2)));
    CORRADE_COMPARE(data[0], Vector2(1.0f, -1.0f));
    CORRADE_COMPARE(data[1], Vector2(0.0f, 0.0f));
    output.unmap();
    #endif
}

struct XfbMultiShader: AbstractShaderProgram {
    typedef Attribute<0, Vector2> Input;

    explicit XfbMultiShader();
};

XfbMultiShader::XfbMultiShader() {
    #ifndef MAGNUM_TARGET_GLES
    Shader vert(
        #ifndef CORRADE_TARGET_APPLE
        Version::GL300
        #else
        Version::GL310
        #endif
        , Shader::Type::Vertex);
    #else
    Shader vert(Version::GLES300, Shader::Type::Vertex);
    Shader frag(Version::GLES300, Shader::Type::Fragment);
    #endif
    CORRADE_INTERNAL_ASSERT_OUTPUT(vert.addSource(
        "in mediump vec2 inputData;\n"
        "out mediump vec2 output1;\n"
        "out mediump float output2;\n"
        "void main() {\n"
        "    output1 = inputData + vec2(1.0, -1.0);\n"
        "    output2 = inputData.x - inputData.y;\n"
        /* Mesa drivers complain that vertex shader doesn't write to
           gl_Position otherwise */
        "    gl_Position = vec4(1.0);\n"
        "}\n").compile());
    #ifndef MAGNUM_TARGET_GLES
    attachShader(vert);
    #else
    /* ES for some reason needs both vertex and fragment shader */
    CORRADE_INTERNAL_ASSERT_OUTPUT(frag.addSource("void main() {}\n").compile());
    attachShaders({vert, frag});
    #endif
    bindAttributeLocation(Input::Location, "inputData");
    /* Non-null-terminated input tested in interleaved() */
    setTransformFeedbackOutputs({"output1", "output2"}, TransformFeedbackBufferMode::SeparateAttributes);
    CORRADE_INTERNAL_ASSERT_OUTPUT(link());
}

void TransformFeedbackGLTest::attachBases() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    /* Bind some FB to avoid errors on contexts w/o default FB */
    Renderbuffer color;
    color.setStorage(RenderbufferFormat::RGBA8, Vector2i{32});
    Framebuffer fb{{{}, Vector2i{32}}};
    fb.attachRenderbuffer(Framebuffer::ColorAttachment{0}, color)
      .bind();

    XfbMultiShader shader;

    Buffer input{Buffer::TargetHint::Array};
    input.setData(inputData, BufferUsage::StaticDraw);
    Buffer output1{Buffer::TargetHint::TransformFeedback},
        output2{Buffer::TargetHint::TransformFeedback};
    output1.setData({nullptr, 2*sizeof(Vector2)}, BufferUsage::StaticRead);
    output2.setData({nullptr, 2*sizeof(Float)}, BufferUsage::StaticRead);

    Mesh mesh;
    mesh.setPrimitive(MeshPrimitive::Points)
        .addVertexBuffer(input, 0, XfbMultiShader::Input{})
        .setCount(2);

    TransformFeedback feedback;
    feedback.attachBuffers(0, {&output1, &output2});

    MAGNUM_VERIFY_NO_GL_ERROR();

    Renderer::enable(Renderer::Feature::RasterizerDiscard);
    feedback.begin(shader, TransformFeedback::PrimitiveMode::Points);
    shader.draw(mesh);
    feedback.end();

    MAGNUM_VERIFY_NO_GL_ERROR();

    #ifdef MAGNUM_TARGET_WEBGL
    CORRADE_SKIP("Can't map buffers on WebGL.");
    #else
    auto data1 = Containers::arrayCast<const Vector2>(output1.mapRead(0, 2*sizeof(Vector2)));
    CORRADE_COMPARE(data1[0], Vector2(1.0f, -1.0f));
    CORRADE_COMPARE(data1[1], Vector2(0.0f, 0.0f));
    output1.unmap();

    auto data2 = Containers::arrayCast<const Float>(output2.mapRead(0, 2*sizeof(Float)));
    CORRADE_COMPARE(data2[0], 0.0f);
    CORRADE_COMPARE(data2[1], -2.0f);
    output2.unmap();
    #endif
}

void TransformFeedbackGLTest::attachRanges() {
    #ifndef MAGNUM_TARGET_GLES
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    #endif

    /* Bind some FB to avoid errors on contexts w/o default FB */
    Renderbuffer color;
    color.setStorage(RenderbufferFormat::RGBA8, Vector2i{32});
    Framebuffer fb{{{}, Vector2i{32}}};
    fb.attachRenderbuffer(Framebuffer::ColorAttachment{0}, color)
      .bind();

    Buffer input{Buffer::TargetHint::Array};
    input.setData(inputData, BufferUsage::StaticDraw);
    Buffer output1{Buffer::TargetHint::TransformFeedback},
        output2{Buffer::TargetHint::TransformFeedback};
    output1.setData({nullptr, 512 + 2*sizeof(Vector2)}, BufferUsage::StaticRead);
    output2.setData({nullptr, 768 + 2*sizeof(Float)}, BufferUsage::StaticRead);

    XfbMultiShader shader;

    Mesh mesh;
    mesh.setPrimitive(MeshPrimitive::Points)
        .addVertexBuffer(input, 0, XfbMultiShader::Input{})
        .setCount(2);

    TransformFeedback feedback;
    feedback.attachBuffers(0, {
        {&output1, 256, 2*sizeof(Vector2)},
        {&output2, 512, 2*sizeof(Float)}
    });

    MAGNUM_VERIFY_NO_GL_ERROR();

    Renderer::enable(Renderer::Feature::RasterizerDiscard);
    feedback.begin(shader, TransformFeedback::PrimitiveMode::Points);
    shader.draw(mesh);
    feedback.end();

    MAGNUM_VERIFY_NO_GL_ERROR();

    #ifdef MAGNUM_TARGET_WEBGL
    CORRADE_SKIP("Can't map buffers on WebGL.");
    #else
    auto data1 = Containers::arrayCast<const Vector2>(output1.mapRead(256, 2*sizeof(Vector2)));
    CORRADE_COMPARE(data1[0], Vector2(1.0f, -1.0f));
    CORRADE_COMPARE(data1[1], Vector2(0.0f, 0.0f));
    output1.unmap();

    auto data2 = Containers::arrayCast<const Float>(output2.mapRead(512, 2*sizeof(Float)));
    CORRADE_COMPARE(data2[0], 0.0f);
    CORRADE_COMPARE(data2[1], -2.0f);
    output2.unmap();
    #endif
}

#ifndef MAGNUM_TARGET_GLES
void TransformFeedbackGLTest::interleaved() {
    auto&& data = InterleavedData[testCaseInstanceId()];
    setTestCaseDescription(data.name);

    /* ARB_transform_feedback3 needed for gl_SkipComponents1 */
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback3>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback3::string() << "is not supported.");

    /* Bind some FB to avoid errors on contexts w/o default FB */
    Renderbuffer color;
    color.setStorage(RenderbufferFormat::RGBA8, Vector2i{32});
    Framebuffer fb{{{}, Vector2i{32}}};
    fb.attachRenderbuffer(Framebuffer::ColorAttachment{0}, color)
      .bind();

    struct XfbInterleavedShader: AbstractShaderProgram {
        typedef Attribute<0, Vector2> Input;

        explicit XfbInterleavedShader(Containers::StringView output1Name, Containers::StringView glSkipComponents1Name, Containers::StringView output2Name) {
            Shader vert(
                #ifndef CORRADE_TARGET_APPLE
                Version::GL300
                #else
                Version::GL310
                #endif
                , Shader::Type::Vertex);
            CORRADE_INTERNAL_ASSERT_OUTPUT(vert.addSource(
                "in mediump vec2 inputData;\n"
                "out mediump vec2 output1;\n"
                "out mediump float output2;\n"
                "void main() {\n"
                "    output1 = inputData + vec2(1.0, -1.0);\n"
                "    output2 = inputData.x - inputData.y + 5.0;\n"
                /* Mesa drivers complain that vertex shader doesn't write to
                   gl_Position otherwise */
                "    gl_Position = vec4(1.0);\n"
                "}\n").compile());
            attachShader(vert);
            bindAttributeLocation(Input::Location, "inputData");
            setTransformFeedbackOutputs({output1Name, glSkipComponents1Name, output2Name}, TransformFeedbackBufferMode::InterleavedAttributes);
            CORRADE_INTERNAL_ASSERT_OUTPUT(link());
        }
    } shader{data.output1Name, data.glSkipComponents1Name, data.output2Name};

    Buffer input{Buffer::TargetHint::Array};
    input.setData(inputData, BufferUsage::StaticDraw);
    Buffer output{Buffer::TargetHint::TransformFeedback};
    output.setData({nullptr, 4*sizeof(Vector2)}, BufferUsage::StaticRead);

    Mesh mesh;
    mesh.setPrimitive(MeshPrimitive::Points)
        .addVertexBuffer(input, 0, XfbInterleavedShader::Input{})
        .setCount(2);

    TransformFeedback feedback;
    feedback.attachBuffer(0, output);

    MAGNUM_VERIFY_NO_GL_ERROR();

    Renderer::enable(Renderer::Feature::RasterizerDiscard);
    feedback.begin(shader, TransformFeedback::PrimitiveMode::Points);
    shader.draw(mesh);
    feedback.end();

    MAGNUM_VERIFY_NO_GL_ERROR();

    auto outputData = Containers::arrayCast<const Vector2>(output.mapRead(0, 4*sizeof(Vector2)));
    CORRADE_COMPARE(outputData[0], Vector2(1.0f, -1.0f));
    CORRADE_COMPARE(outputData[1].y(), 5.0f);
    CORRADE_COMPARE(outputData[2], Vector2(0.0f, 0.0f));
    CORRADE_COMPARE(outputData[3].y(), 3.0f);
    output.unmap();
}

void TransformFeedbackGLTest::draw() {
    auto&& data = DrawData[testCaseInstanceId()];
    setTestCaseDescription(data.name);

    /* ARB_transform_feedback2 needed as base, other optional */
    if(!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback2>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback2::string() << "is not supported.");
    if(data.stream && (!Context::current().isExtensionSupported<Extensions::ARB::transform_feedback3>() || TransformFeedback::maxVertexStreams() < 2))
        CORRADE_SKIP(Extensions::ARB::transform_feedback3::string() << "is not supported well enough.");
    if(data.instances && !Context::current().isExtensionSupported<Extensions::ARB::transform_feedback_instanced>())
        CORRADE_SKIP(Extensions::ARB::transform_feedback_instanced::string() << "is not supported.");

    /* Bind some FB to avoid errors on contexts w/o default FB */
    Renderbuffer color;
    color.setStorage(RenderbufferFormat::RGBA8, Vector2i{1});
    Framebuffer fb{{{}, Vector2i{1}}};
    fb.attachRenderbuffer(Framebuffer::ColorAttachment{0}, color)
      .bind();

    struct XfbShader: AbstractShaderProgram {
        explicit XfbShader(UnsignedInt stream) {
            Shader vert{Version::GL320, Shader::Type::Vertex},
                geom{Version::GL320, Shader::Type::Geometry};
            vert.addSource(
                "out mediump vec2 vertexOutput;\n"
                "void main() {\n"
                "    vertexOutput = vec2(0.3);\n"
                "    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);\n"
                "}\n");
            if(stream) geom.addSource(Utility::format(
                "#extension GL_ARB_gpu_shader5: require\n"
                "#define STREAM {}\n"
                "layout(stream = 0) out mediump float otherOutput;\n"
                "layout(stream = STREAM) out mediump vec2 geomOutput;\n",
                stream));
            else geom.addSource(
                "out mediump vec2 geomOutput;\n");
            geom.addSource(
                "layout(points) in;\n"
                "layout(points, max_vertices = 1) out;\n"
                "in mediump vec2 vertexOutput[];\n"
                "void main() {\n"
                "    geomOutput = vertexOutput[0] - vec2(0.1);\n");
            if(stream) geom.addSource(
                "    EmitStreamVertex(STREAM);\n");
            else geom.addSource(
                "    EmitVertex();\n");
            geom.addSource("}\n");
            CORRADE_INTERNAL_ASSERT_OUTPUT(vert.compile() && geom.compile());

            attachShaders({vert, geom});
            setTransformFeedbackOutputs({"geomOutput"}, TransformFeedbackBufferMode::SeparateAttributes);
            CORRADE_INTERNAL_ASSERT_OUTPUT(link());
        }
    } xfbShader{data.stream};

    Buffer outputBuffer;
    outputBuffer.setData({nullptr, 32*sizeof(Vector2)}, BufferUsage::StaticDraw);

    Mesh inputMesh;
    inputMesh.setPrimitive(MeshPrimitive::Points)
        .setCount(6);

    TransformFeedback feedback;
    feedback.attachBuffer(0, outputBuffer);

    MAGNUM_VERIFY_NO_GL_ERROR();

    PrimitiveQuery queryStream0{PrimitiveQuery::Target::TransformFeedbackPrimitivesWritten},
        queryStreamN{PrimitiveQuery::Target::TransformFeedbackPrimitivesWritten};

    queryStream0.begin();
    if(data.stream)
        queryStreamN.begin(data.stream);

    Renderer::enable(Renderer::Feature::RasterizerDiscard);
    feedback.begin(xfbShader, TransformFeedback::PrimitiveMode::Points);
    xfbShader.draw(inputMesh);
    feedback.end();
    Renderer::disable(Renderer::Feature::RasterizerDiscard);

    if(data.stream)
        queryStreamN.end();
    queryStream0.end();

    MAGNUM_VERIFY_NO_GL_ERROR();

    CORRADE_COMPARE(queryStream0.result<UnsignedInt>(), data.countStream0);
    if(data.stream)
        CORRADE_COMPARE(queryStreamN.result<UnsignedInt>(), data.countStreamN);

    struct DrawShader: AbstractShaderProgram {
        typedef Attribute<0, Vector2> Input;

        explicit DrawShader() {
            Shader vert{Version::GL320, Shader::Type::Vertex},
                frag{Version::GL320, Shader::Type::Fragment};
            vert.addSource(
                "in mediump vec2 inputData;\n"
                "out mediump vec2 interleaved;\n"
                "void main() {\n"
                "    interleaved = inputData;\n"
                "    gl_Position = vec4(1.0);\n"
                "}\n");
            frag.addSource(
                "in mediump vec2 interleaved;\n"
                "out mediump float outputData;\n"
                "void main() {\n"
                "    outputData = interleaved.x + 2*interleaved.y;\n"
                "}\n");
            CORRADE_INTERNAL_ASSERT_OUTPUT(vert.compile() && frag.compile());

            attachShaders({vert, frag});
            bindAttributeLocation(Input::Location, "inputData");
            CORRADE_INTERNAL_ASSERT_OUTPUT(link());
        }
    } drawShader;

    Renderer::setPointSize(2.0f);

    Mesh outputMesh;
    outputMesh.setPrimitive(MeshPrimitive::Points)
        .addVertexBuffer(outputBuffer, 0, DrawShader::Input{});
    MeshView outputMeshView{outputMesh};
    if(data.meshView)
        outputMeshView.setInstanceCount(data.instances);
    else
        outputMesh.setInstanceCount(data.instances);

    PrimitiveQuery q{PrimitiveQuery::Target::PrimitivesGenerated};
    q.begin();
    if(data.meshView)
        drawShader.drawTransformFeedback(outputMeshView, feedback, data.stream);
    else
        drawShader.drawTransformFeedback(outputMesh, feedback, data.stream);
    q.end();

    MAGNUM_VERIFY_NO_GL_ERROR();

    CORRADE_COMPARE(q.result<UnsignedInt>(), data.countDraw);
    CORRADE_COMPARE(Containers::arrayCast<UnsignedByte>(fb.read({{}, Vector2i{1}}, {PixelFormat::RGBA, PixelType::UnsignedByte}).data())[0], 153);

    MAGNUM_VERIFY_NO_GL_ERROR();
}
#endif

}}}}

CORRADE_TEST_MAIN(Magnum::GL::Test::TransformFeedbackGLTest)
