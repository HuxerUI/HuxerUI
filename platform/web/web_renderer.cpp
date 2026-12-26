#include "web_renderer.h"
#include "internal_access.h"

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <limits>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <emscripten.h>

#include "graphics/bitmap_internal.h"
#include "graphics/path_internal.h"
#include "graphics/paint_internal.h"
#include "resources/resource_internal.h"
#include "graphics/shadow_internal.h"
#include "text/text_input_internal.h"
#include "text/text_internal.h"
#include "text/font_internal.h"
#include "web_external_texture_internal.h"
#include "web_text_internal.h"

namespace huxerui::detail {

namespace {

using emscripten::val;

// clang-format off
EM_JS(emscripten::EM_VAL, CreateWebBackdrop, (), {
  const canvas = document.createElement("canvas");
  const probe = document.createElement("canvas");
  const probeContext = probe.getContext("2d");
  if (!probeContext) return Emval.toHandle(null);
  const supportsFilter = typeof probeContext.filter === "string";

  const surfacePool = new Map();
  let surfacePoolBytes = 0;
  const maxSurfaceEntries = 32;
  const maxSurfaceBytes = 64 * 1024 * 1024;

  function acquireSurfacePair(w, h, needBlur) {
    const key = w + "x" + h;
    let entry = surfacePool.get(key);
    if (entry) {
      surfacePool.delete(key);
      if (needBlur && !entry.blurContext) {
        const blur = document.createElement("canvas");
        blur.width = w;
        blur.height = h;
        const blurContext = blur.getContext("2d");
        if (blurContext) {
          entry.blur = blur;
          entry.blurContext = blurContext;
          const added = w * h * 4;
          entry.bytes += added;
          surfacePoolBytes += added;
        }
      }
      surfacePool.set(key, entry);
      return entry;
    }
    const capture = document.createElement("canvas");
    capture.width = w;
    capture.height = h;
    const captureContext = capture.getContext("2d");
    if (!captureContext) return null;
    let blur = null;
    let blurContext = null;
    let bytes = w * h * 4;
    if (needBlur) {
      blur = document.createElement("canvas");
      blur.width = w;
      blur.height = h;
      blurContext = blur.getContext("2d");
      if (blurContext) bytes += w * h * 4;
    }
    if (bytes > maxSurfaceBytes) {
      surfacePool.clear();
      surfacePoolBytes = 0;
    } else {
      while (surfacePool.size > 0 &&
             (surfacePool.size >= maxSurfaceEntries || surfacePoolBytes + bytes > maxSurfaceBytes)) {
        const [oldKey, oldEntry] = surfacePool.entries().next().value;
        surfacePoolBytes -= oldEntry.bytes;
        surfacePool.delete(oldKey);
      }
    }
    entry = { capture, captureContext, blur, blurContext, bytes };
    surfacePool.set(key, entry);
    surfacePoolBytes += bytes;
    return entry;
  }

  let gl, sharp, blurred, maxWidth, maxHeight;
  const programs = new Map();

  function shaderContextReady() {
    if (gl !== undefined) return gl !== null && !gl.isContextLost();
    gl = canvas.getContext("webgl2", { alpha: true, premultipliedAlpha: true, preserveDrawingBuffer: true });
    if (!gl) return false;
    [maxWidth, maxHeight] = gl.getParameter(gl.MAX_VIEWPORT_DIMS);
    sharp = gl.createTexture();
    blurred = gl.createTexture();
    gl.disable(gl.DITHER);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, true);
    gl.pixelStorei(gl.UNPACK_COLORSPACE_CONVERSION_WEBGL, gl.NONE);
    for (const texture of [sharp, blurred]) {
      gl.bindTexture(gl.TEXTURE_2D, texture);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    }
    const points = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, points);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    gl.enableVertexAttribArray(0);
    return true;
  }

  function compile(stage, source) {
    const shader = gl.createShader(stage);
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {
      const message = gl.getShaderInfoLog(shader);
      gl.deleteShader(shader);
      throw new Error(message);
    }
    return shader;
  }

  function programFor(code, count, es300) {
    const key = (es300 ? "300:" : "100:") + count + ":" + code;
    if (programs.has(key)) return programs.get(key);
    const version = es300 ? "#version 300 es\n" : "#version 100\n";
    const sample = es300 ? "texture" : "texture2D";
    const vertex = compile(gl.VERTEX_SHADER, version +
        (es300 ? "in" : "attribute") + " vec2 point; void main(){gl_Position=vec4(point,0.,1.);}");
    let fragment;
    let program;
    let result = null;
    try {
      fragment = compile(gl.FRAGMENT_SHADER, version + `
precision highp float;
struct HuxerUIBackdropInput { vec2 position; vec2 size; vec4 corner_radii; };
uniform sampler2D sharp, blurred;
uniform vec2 capture_origin, capture_size, effect_size, offset;
uniform vec4 effect_radii, bounds;
uniform mat2 to_device, to_local;
uniform float args[` + Math.max(1, count) + `];
` + (es300 ? "out vec4 result;" : "") + `
` + "\n#define huxerui_parameter(sample_data, index) args[index]\n" + `
vec2 huxerui_sample_uv(vec2 position) {
  return (to_device * clamp(position, bounds.xy, bounds.zw) + offset - capture_origin) / capture_size;
}
vec4 huxerui_sample_backdrop(HuxerUIBackdropInput sample_data, vec2 position) {
  return ` + sample + `(sharp, huxerui_sample_uv(position));
}
vec4 huxerui_sample_blurred_backdrop(HuxerUIBackdropInput sample_data, vec2 position) {
  return ` + sample + `(blurred, huxerui_sample_uv(position));
}
` + code + `
void main() {
  vec2 device = capture_origin + vec2(gl_FragCoord.x, capture_size.y - gl_FragCoord.y);
  vec2 position = to_local * (device - offset);
  HuxerUIBackdropInput sample_data = HuxerUIBackdropInput(position, effect_size, effect_radii);
  ` + (es300 ? "result" : "gl_FragColor") + ` = huxerui_backdrop(sample_data);
}
`);
      program = gl.createProgram();
      gl.attachShader(program, vertex);
      gl.attachShader(program, fragment);
      gl.bindAttribLocation(program, 0, "point");
      gl.linkProgram(program);
      if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
      const uniforms = {};
      for (const name of ["sharp", "blurred", "capture_origin", "capture_size", "effect_size", "offset",
                          "effect_radii", "bounds", "to_device", "to_local", "args[0]"]) {
        uniforms[name] = gl.getUniformLocation(program, name);
      }
      result = { program, uniforms };
    } catch (error) {
      if (program) gl.deleteProgram(program);
      console.error("HuxerUI could not compile a Web backdrop shader", error);
    } finally {
      gl.deleteShader(vertex);
      if (fragment) gl.deleteShader(fragment);
    }
    if (programs.size >= 64) {
      const [oldKey, old] = programs.entries().next().value;
      if (old) gl.deleteProgram(old.program);
      programs.delete(oldKey);
    }
    programs.set(key, result);
    return result;
  }

  let lastError;

  // The batch's destination and sampled extent are in device pixels. The WebGL canvas may be larger.
  let output;
  let outputLeft;
  let outputTop;
  let outputWidth;
  let outputHeight;

  const state = {
    capture(context, code, es300, data, count, sigma) {
      output = null;
      const canBlur = sigma > 0 && supportsFilter;
      if (!canBlur && (!code || gl === null)) return;
      const stride = 22 + count;
      const matrix = index => new DOMMatrix(Array.from(data.subarray(index + 16, index + 22)));
      const root = context.getTransform().multiply(matrix(0).inverse());
      const transforms = [];
      let left = context.canvas.width, top = context.canvas.height, right = 0, bottom = 0;
      for (let i = 0; i < data.length; i += stride) {
        const transform = root.multiply(matrix(i));
        transforms.push(transform);
        const [x, y, width, height] = data.subarray(i + 8, i + 12);
        const corners = [transform.transformPoint({x, y}),
                         transform.transformPoint({x: x + width, y}),
                         transform.transformPoint({x, y: y + height}),
                         transform.transformPoint({x: x + width, y: y + height})];
        left = Math.min(left, Math.max(0, Math.floor(Math.min(...corners.map(p => p.x))) - 1));
        top = Math.min(top, Math.max(0, Math.floor(Math.min(...corners.map(p => p.y))) - 1));
        right = Math.max(right, Math.min(context.canvas.width, Math.ceil(Math.max(...corners.map(p => p.x))) + 1));
        bottom = Math.max(bottom, Math.min(context.canvas.height, Math.ceil(Math.max(...corners.map(p => p.y))) + 1));
      }
      const w = right - left, h = bottom - top;
      if (!(w > 0 && h > 0)) return;

      try {
        const surfaces = acquireSurfacePair(w, h, canBlur);
        if (!surfaces) return;
        const { capture, captureContext, blur, blurContext } = surfaces;
        captureContext.globalCompositeOperation = "copy";
        captureContext.drawImage(context.canvas, left, top, w, h, 0, 0, w, h);

        let blurredInput = capture;
        if (canBlur && blurContext) {
          blurContext.globalCompositeOperation = "copy";
          const transform = transforms[0];
          blurContext.filter = "blur(" + sigma * Math.max(Math.hypot(transform.a, transform.b),
                                                         Math.hypot(transform.c, transform.d)) + "px)";
          blurContext.drawImage(capture, 0, 0);
          blurredInput = blur;
        }

        // Keep the Canvas 2D blur when the optional shader cannot run.
        output = blurredInput === capture ? null : blurredInput;
        outputLeft = left;
        outputTop = top;
        outputWidth = w;
        outputHeight = h;
        if (!code || !shaderContextReady() || w > maxWidth || h > maxHeight) return;
        const program = programFor(code, count, es300);
        if (!program) return;

        // Resizing a WebGL canvas recreates its drawing buffer. Reuse it across different batch sizes.
        if (w > canvas.width || h > canvas.height) {
          const { width, height } = canvas;
          if (w > width) canvas.width = w;
          if (h > height) canvas.height = h;
          if (gl.drawingBufferWidth !== canvas.width || gl.drawingBufferHeight !== canvas.height) {
            if (w > width) canvas.width = width;
            if (h > height) canvas.height = height;
            return;
          }
        }

        const upload = (unit, texture, pixels) => {
          gl.activeTexture(gl.TEXTURE0 + unit);
          gl.bindTexture(gl.TEXTURE_2D, texture);
          gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
        };
        upload(0, sharp, capture);
        if (blurredInput !== capture) upload(1, blurred, blurredInput);
        gl.viewport(0, 0, w, h);
        gl.useProgram(program.program);
        const u = program.uniforms;
        gl.uniform1i(u.sharp, 0);
        gl.uniform1i(u.blurred, blurredInput === capture ? 0 : 1);
        gl.uniform2f(u.capture_origin, left, top);
        gl.uniform2f(u.capture_size, w, h);
        gl.enable(gl.SCISSOR_TEST);
        // Clear only the active region so pixels left unwritten by this batch cannot expose an earlier batch.
        gl.scissor(0, 0, w, h);
        gl.clear(gl.COLOR_BUFFER_BIT);
        for (let i = 0; i < data.length; i += stride) {
          const transform = transforms[i / stride];
          const inverse = transform.inverse();
          if (!Number.isFinite(inverse.a)) continue;
          const [x, y, width, height] = data.subarray(i, i + 4);
          const origin = transform.transformPoint({x,y});
          const corners = [origin, transform.transformPoint({x: x + width,y}),
                            transform.transformPoint({x,y: y + height}),
                            transform.transformPoint({x: x + width, y: y + height})];
          const x0 = Math.max(0, Math.floor(Math.min(...corners.map(p => p.x))) - left);
          const y0 = Math.max(0, Math.floor(Math.min(...corners.map(p => p.y))) - top);
          const x1 = Math.min(w, Math.ceil(Math.max(...corners.map(p => p.x))) - left);
          const y1 = Math.min(h, Math.ceil(Math.max(...corners.map(p => p.y))) - top);
          if (x1 <= x0 || y1 <= y0) continue;
          gl.scissor(x0, h - y1, x1 - x0, y1 - y0);
          gl.uniform2f(u.effect_size, width, height);
          gl.uniform2f(u.offset, origin.x, origin.y);
          gl.uniform4fv(u.effect_radii, data.subarray(i + 4, i + 8));
          const outsets = data.subarray(i + 12, i + 16);
          gl.uniform4f(u.bounds, -outsets[3], -outsets[0], width + outsets[1], height + outsets[2]);
          gl.uniformMatrix2fv(u.to_device, false, [transform.a, transform.b, transform.c, transform.d]);
          gl.uniformMatrix2fv(u.to_local, false, [inverse.a, inverse.b, inverse.c, inverse.d]);
          if (count) gl.uniform1fv(u["args[0]"], data.subarray(i + 22, i + stride));
          gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
        }
        gl.disable(gl.SCISSOR_TEST);
        if (gl.getError() === gl.NO_ERROR) output = canvas;
      } catch (error) {
        if (gl) gl.disable(gl.SCISSOR_TEST);
        if (lastError !== String(error)) {
          lastError = String(error);
          console.error("HuxerUI could not render a Web backdrop", error);
        }
      }
    },

    draw(context, rect, radii) {
      if (!output) return;
      context.save();
      try {
        context.beginPath();
        context.roundRect(rect[0], rect[1], rect[2], rect[3], Array.from(radii));
        context.clip();
        context.setTransform(1, 0, 0, 1, 0, 0);
        context.globalAlpha = 1;
        context.globalCompositeOperation = "copy";
        // WebGL renders into the lower-left of the backing canvas. Canvas 2D source coordinates start at the top.
        context.drawImage(output, 0, output.height - outputHeight, outputWidth, outputHeight,
                          outputLeft, outputTop, outputWidth, outputHeight);
      } finally {
        context.restore();
      }
    },
  };
  return Emval.toHandle(state);
});

EM_JS(void, CompositeBackdropGroup,
      (emscripten::EM_VAL target, emscripten::EM_VAL group, float opacity, float x, float y, float w, float h), {
  const context = Emval.toValue(target);
  const canvas = Emval.toValue(group);
  context.save();
  try {
    context.resetTransform();
    context.globalAlpha *= opacity;
    if (context.getContextAttributes && context.getContextAttributes()?.alpha === false) {
      // An opaque target already has alpha 1 everywhere, so source-over interpolates the captured backdrop directly.
      context.globalCompositeOperation = "source-over";
      context.drawImage(canvas, 0, 0);
      return;
    }
    // The inherited pixels already contain the parent. Interpolate both color and alpha there.
    context.globalCompositeOperation = "destination-out";
    context.fillStyle = "black";
    context.fillRect(x, y, w, h);
    context.globalCompositeOperation = "lighter";
    context.drawImage(canvas, x, y, w, h, x, y, w, h);
    context.globalCompositeOperation = "source-over";
    const outside = new Path2D();
    outside.rect(0, 0, canvas.width, canvas.height);
    outside.rect(x, y, w, h);
    context.clip(outside, "evenodd");
    context.drawImage(canvas, 0, 0);
  } finally {
    context.restore();
  }
});

EM_JS(void, DrawExteriorShadow,
      (emscripten::EM_VAL target, emscripten::EM_VAL source, emscripten::EM_VAL outline, emscripten::EM_VAL layer,
       const char* color, float blur, float dx, float dy, float x, float y, float width, float height), {
  const output = Emval.toValue(target);
  const caster = Emval.toValue(source);
  const excludedPath = Emval.toValue(outline);
  const canvas = Emval.toValue(layer);
  const matrix = output.getTransform();
  const w = Math.abs(matrix.a * width) + Math.abs(matrix.c * height);
  const h = Math.abs(matrix.b * width) + Math.abs(matrix.d * height);
  const bounds = new Path2D();
  bounds.rect(x, y, width, height);
  let context = output;
  let left, top;
  if (canvas) {
    // A nonzero winding path cannot be inverted with an even-odd clip. Isolate just the visible shadow.
    const center = matrix.transformPoint({x: x + width / 2, y: y + height / 2});
    left = Math.max(0, Math.floor(center.x - w / 2));
    top = Math.max(0, Math.floor(center.y - h / 2));
    const columns = Math.min(output.canvas.width, Math.ceil(center.x + w / 2)) - left;
    const rows = Math.min(output.canvas.height, Math.ceil(center.y + h / 2)) - top;
    if (!(columns > 0 && rows > 0)) return;
    if (canvas.width !== columns) canvas.width = columns;
    if (canvas.height !== rows) canvas.height = rows;
    // The destination samples this mask after every fill. Avoid repeated GPU readbacks on software canvases.
    context = canvas.getContext("2d", {willReadFrequently: true});
    if (!context) return;
    context.clearRect(0, 0, columns, rows);
    matrix.e -= left;
    matrix.f -= top;
  }
  context.save();
  context.setTransform(matrix);
  context.clip(bounds);
  if (!canvas) {
    bounds.addPath(excludedPath);
    context.clip(bounds, "evenodd");
  }
  context.translate(dx, dy);
  if (blur > 0) {
    // Canvas shadow offsets use device pixels. Keep the opaque source outside the clipped output.
    const shift = Math.ceil(w) + 2;
    const transform = context.getTransform();
    transform.e += shift;
    context.setTransform(transform);
    context.shadowOffsetX = -shift;
    context.shadowColor = UTF8ToString(color);
    context.shadowBlur = blur;
    context.fillStyle = "black";
  } else {
    context.fillStyle = UTF8ToString(color);
  }
  context.fill(caster, canvas ? "nonzero" : "evenodd");
  context.restore();
  if (canvas) {
    context.save();
    context.setTransform(matrix);
    context.globalCompositeOperation = "destination-out";
    context.fill(excludedPath);
    context.restore();
    output.save();
    output.resetTransform();
    output.drawImage(canvas, left, top);
    output.restore();
  }
});

EM_JS(bool, PrepareWebFont, (const char* name, const void* data, std::size_t size), {
  const family = UTF8ToString(name);
  const fonts = Module.huxerUIFontFaces ||= new Map();
  let entry = fonts.get(family);
  if (entry) return entry.ready;
  entry = { ready: false, font: null };
  fonts.set(family, entry);
  try {
    // Decoding is asynchronous, so the browser must own a copy independent of the Wasm source bytes.
    const font = new FontFace(family, HEAPU8.slice(data, data + size));
    entry.font = font;
    font.load().then(() => {
      // Map identity rejects retired applications; entry identity rejects fonts released during decoding.
      if (Module.huxerUIFontFaces !== fonts || fonts.get(family) !== entry) return;
      document.fonts.add(font);
      entry.ready = true;
      if (!fonts.notificationPending) {
        fonts.notificationPending = true;
        queueMicrotask(() => {
          fonts.notificationPending = false;
          if (Module.huxerUIFontFaces === fonts) Module._huxerui_web_fonts_changed();
        });
      }
    }).catch(error => {
      if (Module.huxerUIFontFaces === fonts && fonts.get(family) === entry) {
        console.error("HuxerUI could not decode a custom font; using the system font", error);
      }
    });
  } catch (error) {
    console.error("HuxerUI could not prepare a custom font; using the system font", error);
  }
  return false;
});

EM_JS(void, ReleaseWebFont, (const char* name), {
  const family = UTF8ToString(name);
  const fonts = Module.huxerUIFontFaces;
  const entry = fonts && fonts.get(family);
  if (!entry) return;
  if (entry.font) document.fonts.delete(entry.font);
  fonts.delete(family);
});

EM_JS(
    void,
    RequestWebImageDecode,
    (std::uintptr_t session_id, std::uint64_t image_id, const void* data, std::size_t size,
     const char* mime_type, std::uint32_t width, std::uint32_t height),
    {
      const sessions = Module.huxerUIWebSessions;
      const session = sessions && sessions.get(session_id);
      if (!session || session.images.has(image_id)) {
        return;
      }
      if ((session.imageFailures.get(image_id) || 0) >= 3) {
        return;
      }
      session.images.set(image_id, null);
      const bytes = HEAPU8.slice(data, data + size);
      const store = (image) => {
        const current = sessions.get(session_id);
        if (!current) {
          try {
            if (image.close) image.close();
          } catch (error) {
            console.error("HuxerUI Web decoded image cleanup failed", error);
          }
          return;
        }
        const byteSize = Math.max(0, image.width * image.height * 4);
        const budget = 64 * 1024 * 1024;
        const evictOldest = () => {
          for (const [identity, cached] of current.images) {
            if (identity === image_id || !cached) {
              continue;
            }
            current.images.delete(identity);
            current.imageBytes = Math.max(
                0,
                current.imageBytes - (current.imageSizes.get(identity) || 0)
            );
            current.imageSizes.delete(identity);
            try {
              if (cached.close) {
                cached.close();
              }
            } catch (error) {
              console.error("HuxerUI Web cached image cleanup failed", error);
            }
            return true;
          }
          return false;
        };
        while (current.imageBytes > Math.max(0, budget - byteSize) && evictOldest()) {
        }
        current.images.delete(image_id);
        current.images.set(image_id, image);
        current.imageSizes.set(image_id, byteSize);
        current.imageBytes += byteSize;
        current.imageFailures.delete(image_id);
        if (!width) {
          Module._huxerui_web_image_ready(session_id);
        }
      };
      const fail = (error) => {
        const current = sessions.get(session_id);
        if (current) {
          current.images.delete(image_id);
          const failures = (current.imageFailures.get(image_id) || 0) + 1;
          current.imageFailures.delete(image_id);
          current.imageFailures.set(image_id, failures);
          while (current.imageFailures.size > 256) {
            current.imageFailures.delete(current.imageFailures.keys().next().value);
          }
          if (failures < 3) {
            setTimeout(() => {
              if (sessions.get(session_id) === current && !current.images.has(image_id)) {
                Module._huxerui_web_image_ready(session_id);
              }
            }, failures * 500);
          }
        }
        console.error("HuxerUI Web image decode failed", error);
      };
      try {
        if (width) {
          const canvas = document.createElement("canvas");
          canvas.width = width;
          canvas.height = height;
          const context = canvas.getContext("2d");
          context.putImageData(new ImageData(new Uint8ClampedArray(bytes.buffer), width, height), 0, 0);
          store(canvas);
        } else {
          createImageBitmap(new Blob([bytes], { type: UTF8ToString(mime_type) })).then(store).catch(fail);
        }
      } catch (error) {
        fail(error);
      }
    }
);

EM_JS(void, StartWebBitmapCodec,
      (emscripten::EM_VAL handle, std::uintptr_t callback, const void* data, std::size_t size,
       const char* mime, std::uint32_t width, std::uint32_t height, double quality), {
  const operation = Emval.toValue(handle);
  operation.callback = callback;
  const finish = (value) => {
    const target = operation.callback;
    operation.callback = 0;
    if (target) Module._huxerui_web_bitmap_complete(target, Emval.toHandle(value));
  };
  const makeCanvas = (w, h) => {
    const canvas = document.createElement("canvas");
    canvas.width = w;
    canvas.height = h;
    return canvas;
  };
  try {
    const bytes = HEAPU8.slice(data, data + size);
    const type = UTF8ToString(mime);
    if (width) {
      const canvas = makeCanvas(width, height);
      canvas.getContext("2d").putImageData(
          new ImageData(new Uint8ClampedArray(bytes.buffer), width, height), 0, 0);
      canvas.toBlob((blob) => {
        if (!operation.callback) return;
        if (!blob || blob.type !== type) {
          finish(null);
          return;
        }
        blob.arrayBuffer().then((buffer) => finish({ bytes: new Uint8Array(buffer) }), () => finish(null));
      }, type, quality);
    } else {
      createImageBitmap(new Blob([bytes], { type }), { imageOrientation: "from-image" }).then((image) => {
        try {
          if (!operation.callback) return;
          const canvas = makeCanvas(image.width, image.height);
          const context = canvas.getContext("2d");
          context.drawImage(image, 0, 0);
          const pixels = context.getImageData(0, 0, image.width, image.height).data;
          finish({ width: image.width, height: image.height, bytes: pixels });
        } finally {
          image.close();
        }
      }).catch(() => finish(null));
    }
  } catch (_) {
    finish(null);
  }
});

EM_JS(void, CancelWebBitmapCodec, (emscripten::EM_VAL handle), {
  Emval.toValue(handle).callback = 0;
});

EM_JS(emscripten::EM_VAL, GetWebImage, (std::uintptr_t session_id, std::uint64_t image_id), {
  const sessions = Module.huxerUIWebSessions;
  const session = sessions && sessions.get(session_id);
  const image = session && session.images.get(image_id);
  if (image) {
    session.images.delete(image_id);
    session.images.set(image_id, image);
  }
  return Emval.toHandle(image || null);
});

EM_JS(emscripten::EM_VAL, MakeWebBitmapCanvas, (unsigned int width, unsigned int height, const void* pixels), {
  const canvas = document.createElement('canvas');
  canvas.width = width;
  canvas.height = height;
  if (pixels) {
    const image = new ImageData(new Uint8ClampedArray(HEAPU8.slice(pixels, pixels + width * height * 4)), width, height);
    canvas.getContext('2d').putImageData(image, 0, 0);
  }
  return Emval.toHandle(canvas);
});

EM_JS(bool, ReadWebCanvas, (emscripten::EM_VAL handle, unsigned int width, unsigned int height, void* pixels), {
  try {
    const canvas = Emval.toValue(handle);
    HEAPU8.set(canvas.getContext('2d').getImageData(0, 0, width, height).data, pixels);
    return true;
  } catch (error) {
    return false;
  }
});

EM_JS(int, SegmentWebGraphemes,
      (const char* text_ptr, std::size_t text_len, const char* locale_ptr,
       std::uint32_t* out_ptr, std::uint32_t max_out), {
  try {
    if (typeof Intl === "undefined" || typeof Intl.Segmenter === "undefined") {
      return -1;
    }
    const localeKey = locale_ptr ? UTF8ToString(locale_ptr) : "";
    const cache = Module.huxerUISegmenters ||= new Map();
    let segmenter = cache.get(localeKey);
    if (!segmenter) {
      segmenter = new Intl.Segmenter(localeKey || undefined, { granularity: "grapheme" });
      if (cache.size >= 32) {
        cache.delete(cache.keys().next().value);
      }
      cache.set(localeKey, segmenter);
    }
    const text = UTF8ToString(text_ptr, text_len);
    const outBase = out_ptr >>> 2;
    let count = 0;
    let previous = 0;
    HEAPU32[outBase + count++] = 0;
    for (const part of segmenter.segment(text)) {
      const index = part.index >>> 0;
      if (index > previous && index < text.length) {
        if (count + 1 >= max_out) {
          return -2;
        }
        HEAPU32[outBase + count++] = index;
        previous = index;
      }
    }
    if (count >= max_out) {
      return -2;
    }
    HEAPU32[outBase + count++] = text.length >>> 0;
    return count;
  } catch (_) {
    return -1;
  }
});

EM_JS(void, ConfigureWebTextContext,
      (emscripten::EM_VAL context_handle, const char* direction_ptr, const char* lang_ptr), {
  const context = Emval.toValue(context_handle);
  context.textBaseline = "alphabetic";
  context.direction = UTF8ToString(direction_ptr);
  context.lang = UTF8ToString(lang_ptr);
});

// Lazy fragment measurement and decorated text runs measure on context_ while earlier Save opcodes are still buffered
// in command_ops_ and have not yet executed context.save(), so preserve_state restores context properties afterward.
EM_JS(float, MeasureWebTextWidth,
      (emscripten::EM_VAL context_handle, const char* font_ptr, const char* direction_ptr, const char* lang_ptr,
       const char* text_ptr, std::size_t text_len, int preserve_state), {
  const context = Emval.toValue(context_handle);
  if (preserve_state) {
    const prevFont = context.font;
    const prevBaseline = context.textBaseline;
    const prevDir = context.direction;
    const prevLang = context.lang;
    if (font_ptr) {
      context.font = UTF8ToString(font_ptr);
    }
    context.textBaseline = "alphabetic";
    if (direction_ptr) {
      context.direction = UTF8ToString(direction_ptr);
    }
    if (lang_ptr) {
      context.lang = UTF8ToString(lang_ptr);
    }
    const measured = context.measureText(UTF8ToString(text_ptr, text_len));
    if (prevFont !== undefined) context.font = prevFont; else delete context.font;
    if (prevBaseline !== undefined) context.textBaseline = prevBaseline; else delete context.textBaseline;
    if (prevDir !== undefined) context.direction = prevDir; else delete context.direction;
    if (prevLang !== undefined) context.lang = prevLang; else delete context.lang;
    const width = measured && measured.width;
    return Number.isFinite(width) ? width : 0;
  }
  if (font_ptr) {
    context.font = UTF8ToString(font_ptr);
  }
  const measured = context.measureText(UTF8ToString(text_ptr, text_len));
  const width = measured && measured.width;
  return Number.isFinite(width) ? width : 0;
});

EM_JS(void, MeasureWebFontMetrics, (emscripten::EM_VAL context_handle, const char* font_ptr, float* out_ptr), {
  const context = Emval.toValue(context_handle);
  const prevFont = context.font;
  const prevBaseline = context.textBaseline;
  context.font = UTF8ToString(font_ptr);
  context.textBaseline = "alphabetic";
  const measured = context.measureText("Mg");
  if (prevFont !== undefined) context.font = prevFont; else delete context.font;
  if (prevBaseline !== undefined) context.textBaseline = prevBaseline; else delete context.textBaseline;
  const base = out_ptr >>> 2;
  const num = (value, fallback) => (typeof value === "number" && Number.isFinite(value) ? value : fallback);
  const fallbackAscent = HEAPF32[base];
  const fallbackDescent = HEAPF32[base + 1];
  const actualAscent = num(measured && measured.actualBoundingBoxAscent, fallbackAscent);
  const actualDescent = num(measured && measured.actualBoundingBoxDescent, fallbackDescent);
  HEAPF32[base] = num(measured && measured.fontBoundingBoxAscent, actualAscent);
  HEAPF32[base + 1] = num(measured && measured.fontBoundingBoxDescent, actualDescent);
});

EM_JS(void, MeasureWebTextRun,
      (emscripten::EM_VAL context_handle, const char* font_ptr, const char* direction_ptr, const char* lang_ptr,
       const char* text_ptr, std::size_t text_len, float* out_ptr), {
  const context = Emval.toValue(context_handle);
  context.font = UTF8ToString(font_ptr);
  context.direction = UTF8ToString(direction_ptr);
  context.lang = UTF8ToString(lang_ptr);
  const measured = context.measureText(UTF8ToString(text_ptr, text_len));
  const base = out_ptr >>> 2;
  const num = (value, fallback) => (typeof value === "number" && Number.isFinite(value) ? value : fallback);
  const advance = num(measured && measured.width, 0);
  HEAPF32[base] = advance;
  HEAPF32[base + 1] = num(measured && measured.actualBoundingBoxLeft, 0);
  HEAPF32[base + 2] = num(measured && measured.actualBoundingBoxRight, advance);
  HEAPF32[base + 3] = num(measured && measured.actualBoundingBoxAscent, HEAPF32[base + 3]);
  HEAPF32[base + 4] = num(measured && measured.actualBoundingBoxDescent, HEAPF32[base + 4]);
});

// Viewport scale ratios are passed as 64-bit doubles rather than float32 command operands so fractional-DPR backing
// scales such as 1252 / 1001 map logical viewport edges to exact integer device pixels without rounding drift.
EM_JS(void, ExecuteWebPaintCommands,
      (emscripten::EM_VAL context_handle, const std::uint32_t* ops_ptr, std::uint32_t ops_len,
       const float* floats_ptr, const char* strings_ptr, double scale_x, double scale_y), {
  const context = Emval.toValue(context_handle);
  const u32 = HEAPU32;
  const f32 = HEAPF32;
  let oi = ops_ptr >>> 2;
  const oEnd = oi + ops_len;
  let fi = floats_ptr >>> 2;
  const sBase = strings_ptr >>> 0;

  const colorCache = Module.huxerUIColorStrings ||= new Map();
  function colorString(rgb, a10k) {
    const key = rgb * 16384 + a10k;
    let cached = colorCache.get(key);
    if (cached !== undefined) {
      return cached;
    }
    const r = (rgb >>> 16) & 255;
    const g = (rgb >>> 8) & 255;
    const b = rgb & 255;
    cached = a10k >= 10000
        ? ("rgb(" + r + "," + g + "," + b + ")")
        : ("rgba(" + r + "," + g + "," + b + "," + (a10k / 10000) + ")");
    if (colorCache.size >= 4096) {
      colorCache.clear();
    }
    colorCache.set(key, cached);
    return cached;
  }

  const frameStrings = new Map();
  function internedString(offset) {
    let value = frameStrings.get(offset);
    if (value === undefined) {
      value = UTF8ToString(sBase + offset);
      frameStrings.set(offset, value);
    }
    return value;
  }

  const hasRoundRect = typeof context.roundRect === "function";
  function addRoundedRect(x, y, width, height, tl, tr, br, bl) {
    if (tl === 0 && tr === 0 && br === 0 && bl === 0) {
      context.rect(x, y, width, height);
      return;
    }
    if (hasRoundRect) {
      context.roundRect(x, y, width, height, [tl, tr, br, bl]);
      return;
    }
    const right = x + width;
    const bottom = y + height;
    context.moveTo(x + tl, y);
    context.lineTo(right - tr, y);
    context.arcTo(right, y, right, y + tr, tr);
    context.lineTo(right, bottom - br);
    context.arcTo(right, bottom, right - br, bottom, br);
    context.lineTo(x + bl, bottom);
    context.arcTo(x, bottom, x, bottom - bl, bl);
    context.lineTo(x, y + tl);
    context.arcTo(x, y, x + tl, y, tl);
    context.closePath();
  }

  const lineCaps = ["butt", "round", "square"];
  const lineJoins = ["miter", "round", "bevel"];

  let curFill = -1;
  let curStroke = -1;
  let curFont = -1;
  let hadDash = typeof context.getLineDash === "function" && context.getLineDash().length > 0;
  const stateStack = [];

  function pushState() {
    stateStack.push(curFill, curStroke, curFont, hadDash);
    context.save();
  }
  function popState() {
    context.restore();
    if (stateStack.length >= 4) {
      hadDash = stateStack.pop();
      curFont = stateStack.pop();
      curStroke = stateStack.pop();
      curFill = stateStack.pop();
    } else {
      // A mid-frame FlushCommands() splits an outer Save and its matching Restore across two ExecuteWebPaintCommands
      // calls; invalidate cached style trackers whenever a Restore pops state pushed by an earlier batch.
      curFill = -1;
      curStroke = -1;
      curFont = -1;
      hadDash = true;
    }
  }
  function setSolidFill(rgb, a10k) {
    const key = rgb * 16384 + a10k;
    if (curFill !== key) {
      context.fillStyle = colorString(rgb, a10k);
      curFill = key;
    }
  }
  function setSolidStroke(rgb, a10k) {
    const key = rgb * 16384 + a10k;
    if (curStroke !== key) {
      context.strokeStyle = colorString(rgb, a10k);
      curStroke = key;
    }
  }
  function setFontOffset(offset) {
    if (curFont !== offset) {
      context.font = internedString(offset);
      curFont = offset;
    }
  }
  function applyStrokeStyle(capJoin, dashCount) {
    const width = f32[fi++];
    const miter = f32[fi++];
    const dashOffset = f32[fi++];
    context.lineWidth = width;
    context.lineCap = lineCaps[capJoin & 3];
    context.lineJoin = lineJoins[(capJoin >>> 2) & 3];
    context.miterLimit = miter;
    if (dashCount > 0) {
      const dashes = new Array(dashCount);
      for (let i = 0; i < dashCount; ++i) {
        dashes[i] = f32[fi++];
      }
      context.setLineDash(dashes);
      context.lineDashOffset = dashOffset;
      hadDash = true;
    } else if (hadDash) {
      context.setLineDash([]);
      context.lineDashOffset = 0;
      hadDash = false;
    }
  }
  function tracePath(verbCount) {
    for (let i = 0; i < verbCount; ++i) {
      const verb = u32[oi++];
      if (verb === 0) {
        context.moveTo(f32[fi], f32[fi + 1]);
        fi += 2;
      } else if (verb === 1) {
        context.lineTo(f32[fi], f32[fi + 1]);
        fi += 2;
      } else if (verb === 2) {
        context.quadraticCurveTo(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3]);
        fi += 4;
      } else if (verb === 3) {
        context.bezierCurveTo(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3], f32[fi + 4], f32[fi + 5]);
        fi += 6;
      } else {
        context.closePath();
      }
    }
  }
  function buildLinearGradient(stopCount) {
    const m11 = f32[fi++], m12 = f32[fi++], m21 = f32[fi++], m22 = f32[fi++], dx = f32[fi++], dy = f32[fi++];
    const sx = f32[fi++], sy = f32[fi++], ex = f32[fi++], ey = f32[fi++];
    context.save();
    context.transform(m11, m12, m21, m22, dx, dy);
    const gradient = context.createLinearGradient(sx, sy, ex, ey);
    context.restore();
    for (let i = 0; i < stopCount; ++i) {
      const rgb = u32[oi++];
      const a10k = u32[oi++];
      gradient.addColorStop(f32[fi++], colorString(rgb, a10k));
    }
    return gradient;
  }
  function buildRadialGradient(stopCount) {
    const m11 = f32[fi++], m12 = f32[fi++], m21 = f32[fi++], m22 = f32[fi++], dx = f32[fi++], dy = f32[fi++];
    const cx = f32[fi++], cy = f32[fi++], radius = f32[fi++];
    context.save();
    context.transform(m11, m12, m21, m22, dx, dy);
    const gradient = context.createRadialGradient(cx, cy, 0, cx, cy, radius);
    context.restore();
    for (let i = 0; i < stopCount; ++i) {
      const rgb = u32[oi++];
      const a10k = u32[oi++];
      gradient.addColorStop(f32[fi++], colorString(rgb, a10k));
    }
    return gradient;
  }

  while (oi < oEnd) {
    switch (u32[oi++]) {
      case 1: // Save
        pushState();
        break;
      case 2: // Restore
        popState();
        break;
      case 3: // SetIdentityTransform
        context.setTransform(1, 0, 0, 1, 0, 0);
        break;
      case 4: // Transform
        context.transform(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3], f32[fi + 4], f32[fi + 5]);
        fi += 6;
        break;
      case 5: // MultiplyAlpha
        context.globalAlpha = context.globalAlpha * f32[fi++];
        break;
      case 6: // ClearRect
        context.clearRect(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3]);
        fi += 4;
        break;
      case 7: { // ClipRects
        const count = u32[oi++];
        context.beginPath();
        for (let i = 0; i < count; ++i) {
          context.rect(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3]);
          fi += 4;
        }
        context.clip();
        break;
      }
      case 8: // ClipRoundedRect
        context.beginPath();
        addRoundedRect(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3],
                       f32[fi + 4], f32[fi + 5], f32[fi + 6], f32[fi + 7]);
        fi += 8;
        context.clip();
        break;
      case 9: // SetSolidFill
        setSolidFill(u32[oi++], u32[oi++]);
        break;
      case 10: // SetSolidStroke
        setSolidStroke(u32[oi++], u32[oi++]);
        break;
      case 11: // SetLinearGradientFill
        context.fillStyle = buildLinearGradient(u32[oi++]);
        curFill = -1;
        break;
      case 12: // SetLinearGradientStroke
        context.strokeStyle = buildLinearGradient(u32[oi++]);
        curStroke = -1;
        break;
      case 13: // SetRadialGradientFill
        context.fillStyle = buildRadialGradient(u32[oi++]);
        curFill = -1;
        break;
      case 14: // SetRadialGradientStroke
        context.strokeStyle = buildRadialGradient(u32[oi++]);
        curStroke = -1;
        break;
      case 15: // FillRect
        context.fillRect(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3]);
        fi += 4;
        break;
      case 16: // FillRoundedRect
        context.beginPath();
        addRoundedRect(f32[fi], f32[fi + 1], f32[fi + 2], f32[fi + 3],
                       f32[fi + 4], f32[fi + 5], f32[fi + 6], f32[fi + 7]);
        fi += 8;
        context.fill();
        break;
      case 17: { // StrokeRoundedRect
        const rgb = u32[oi++], a10k = u32[oi++], capJoin = u32[oi++], dashCount = u32[oi++];
        const x = f32[fi++], y = f32[fi++], w = f32[fi++], h = f32[fi++], r = f32[fi++];
        pushState();
        context.beginPath();
        addRoundedRect(x, y, w, h, r, r, r, r);
        setSolidStroke(rgb, a10k);
        applyStrokeStyle(capJoin, dashCount);
        context.stroke();
        popState();
        break;
      }
      case 18: { // StrokeCapsuleOutline
        const rgb = u32[oi++], a10k = u32[oi++];
        const x = f32[fi++], y = f32[fi++], w = f32[fi++], h = f32[fi++], r = f32[fi++], lw = f32[fi++];
        pushState();
        context.beginPath();
        addRoundedRect(x, y, w, h, r, r, r, r);
        setSolidStroke(rgb, a10k);
        context.lineWidth = lw;
        context.stroke();
        popState();
        break;
      }
      case 19: { // DrawLine
        const rgb = u32[oi++], a10k = u32[oi++], capJoin = u32[oi++], dashCount = u32[oi++];
        const x1 = f32[fi++], y1 = f32[fi++], x2 = f32[fi++], y2 = f32[fi++];
        pushState();
        context.beginPath();
        context.moveTo(x1, y1);
        context.lineTo(x2, y2);
        setSolidStroke(rgb, a10k);
        applyStrokeStyle(capJoin, dashCount);
        context.stroke();
        popState();
        break;
      }
      case 20: { // DrawArc
        const rgb = u32[oi++], a10k = u32[oi++], flags = u32[oi++], capJoin = u32[oi++], dashCount = u32[oi++];
        const cx = f32[fi++], cy = f32[fi++], radius = f32[fi++], startAngle = f32[fi++], endAngle = f32[fi++];
        pushState();
        context.beginPath();
        context.arc(cx, cy, radius, startAngle, endAngle, (flags & 1) !== 0);
        if ((flags & 2) !== 0) {
          context.closePath();
        }
        setSolidStroke(rgb, a10k);
        applyStrokeStyle(capJoin, dashCount);
        context.stroke();
        popState();
        break;
      }
      case 21: { // FillCircle
        const rgb = u32[oi++], a10k = u32[oi++];
        context.beginPath();
        context.arc(f32[fi], f32[fi + 1], f32[fi + 2], 0, Math.PI * 2);
        fi += 3;
        setSolidFill(rgb, a10k);
        context.fill();
        break;
      }
      case 22: { // FillPath (brush already set)
        const evenOdd = u32[oi++];
        const verbCount = u32[oi++];
        context.beginPath();
        tracePath(verbCount);
        context.fill(evenOdd ? "evenodd" : "nonzero");
        break;
      }
      case 23: { // StrokePath (brush set inside save)
        const capJoin = u32[oi++];
        const dashCount = u32[oi++];
        const verbCount = u32[oi++];
        applyStrokeStyle(capJoin, dashCount);
        context.beginPath();
        tracePath(verbCount);
        context.stroke();
        break;
      }
      case 24: { // ClipPath
        const evenOdd = u32[oi++];
        const verbCount = u32[oi++];
        context.beginPath();
        tracePath(verbCount);
        context.clip(evenOdd ? "evenodd" : "nonzero");
        break;
      }
      case 25: { // SetupParagraph
        const fontOff = u32[oi++];
        const rtl = u32[oi++];
        const langOff = u32[oi++];
        const cx = f32[fi++], cy = f32[fi++], cw = f32[fi++], ch = f32[fi++];
        context.beginPath();
        context.rect(cx, cy, cw, ch);
        context.clip();
        setFontOffset(fontOff);
        context.textBaseline = "alphabetic";
        context.textAlign = "left";
        context.direction = rtl ? "rtl" : "ltr";
        context.lang = internedString(langOff);
        break;
      }
      case 26: { // FillParagraphText
        const rgb = u32[oi++], a10k = u32[oi++], fontOff = u32[oi++], textOff = u32[oi++];
        const x = f32[fi++], y = f32[fi++];
        setFontOffset(fontOff);
        setSolidFill(rgb, a10k);
        context.fillText(UTF8ToString(sBase + textOff), x, y);
        break;
      }
      case 27: { // FillTextRun
        const rgb = u32[oi++], a10k = u32[oi++], fontOff = u32[oi++];
        const rtl = u32[oi++], langOff = u32[oi++], textOff = u32[oi++];
        const x = f32[fi++], y = f32[fi++];
        setFontOffset(fontOff);
        context.textBaseline = "alphabetic";
        context.textAlign = "left";
        context.direction = rtl ? "rtl" : "ltr";
        context.lang = internedString(langOff);
        setSolidFill(rgb, a10k);
        context.fillText(UTF8ToString(sBase + textOff), x, y);
        break;
      }
      case 28: // SetViewportTransform
        context.setTransform(scale_x, 0, 0, scale_y, 0, 0);
        break;
    }
  }
});
// clang-format on

auto& WebFontOwners() {
  static std::unordered_map<std::uint64_t, std::weak_ptr<const FontFaceData>> owners;
  return owners;
}

void PruneWebFonts() {
  auto& owners = WebFontOwners();
  for (auto entry = owners.begin(); entry != owners.end();) {
    if (entry->second.expired()) {
      const auto name = "huxerui_font_" + std::to_string(entry->first);
      ReleaseWebFont(name.c_str());
      entry = owners.erase(entry);
    } else {
      ++entry;
    }
  }
}

float NumberProperty(const val& object, const char* name, float fallback) {
  const val value = object[name];
  if (value.isUndefined() || value.isNull()) {
    return fallback;
  }
  const double number = value.as<double>();
  return std::isfinite(number) ? static_cast<float>(number) : fallback;
}

std::string CssColor(Color color) {
  std::ostringstream result;
  result << "rgba(" << std::clamp(std::lround(color.red * 255.0F), 0L, 255L) << ','
         << std::clamp(std::lround(color.green * 255.0F), 0L, 255L) << ','
         << std::clamp(std::lround(color.blue * 255.0F), 0L, 255L) << ',' << std::clamp(color.alpha, 0.0F, 1.0F) << ')';
  return result.str();
}

std::string CssFont(const Font& font) {
  if (const auto face = ResolveFontFace(font)) {
    WebFontOwners().insert_or_assign(face->identity, face);
    const auto name = "huxerui_font_" + std::to_string(face->identity);
    if (PrepareWebFont(name.c_str(), face->bytes.data(), face->bytes.size())) {
      return FormatWebCssFont(font, name);
    }
  }
  return FormatWebCssFont(font);
}

const char* CssDirection(TextDirection direction) noexcept {
  return direction == TextDirection::RightToLeft ? "rtl" : "ltr";
}

enum class PaintOp : std::uint32_t {
  Save = 1,
  Restore = 2,
  SetIdentityTransform = 3,
  Transform = 4,
  MultiplyAlpha = 5,
  ClearRect = 6,
  ClipRects = 7,
  ClipRoundedRect = 8,
  SetSolidFill = 9,
  SetSolidStroke = 10,
  SetLinearGradientFill = 11,
  SetLinearGradientStroke = 12,
  SetRadialGradientFill = 13,
  SetRadialGradientStroke = 14,
  FillRect = 15,
  FillRoundedRect = 16,
  StrokeRoundedRect = 17,
  StrokeCapsuleOutline = 18,
  DrawLine = 19,
  DrawArc = 20,
  FillCircle = 21,
  FillPath = 22,
  StrokePath = 23,
  ClipPath = 24,
  SetupParagraph = 25,
  FillParagraphText = 26,
  FillTextRun = 27,
  SetViewportTransform = 28,
};

std::uint32_t PackColorChannel(float channel) noexcept {
  if (!(channel > 0.0F)) {
    return 0U;
  }
  if (channel >= 1.0F) {
    return 255U;
  }
  return static_cast<std::uint32_t>(std::lround(channel * 255.0F));
}

std::uint32_t PackColorRgb(Color color) noexcept {
  return (PackColorChannel(color.red) << 16U) | (PackColorChannel(color.green) << 8U) | PackColorChannel(color.blue);
}

std::uint32_t PackColorAlpha10k(Color color) noexcept {
  if (!(color.alpha > 0.0F)) {
    return 0U;
  }
  if (color.alpha >= 1.0F) {
    return 10000U;
  }
  return static_cast<std::uint32_t>(std::lround(color.alpha * 10000.0F));
}

std::uint32_t PackStrokeCapJoin(const StrokeStyle& style) noexcept {
  std::uint32_t cap = 0U;
  switch (style.cap) {
  case StrokeCap::Butt:
    cap = 0U;
    break;
  case StrokeCap::Round:
    cap = 1U;
    break;
  case StrokeCap::Square:
    cap = 2U;
    break;
  }
  std::uint32_t join = 0U;
  switch (style.join) {
  case StrokeJoin::Miter:
    join = 0U;
    break;
  case StrokeJoin::Round:
    join = 1U;
    break;
  case StrokeJoin::Bevel:
    join = 2U;
    break;
  }
  return cap | (join << 2U);
}

void AppendTextDecorationOps(
    std::vector<std::uint32_t>& ops,
    std::vector<float>& floats,
    float x,
    float baseline,
    float width,
    const TextStyle& style,
    const FontMetrics& metrics
) {
  const bool underline = HasTextDecoration(style.decoration, TextDecoration::Underline);
  const bool strike_through = HasTextDecoration(style.decoration, TextDecoration::StrikeThrough);
  if (!underline && !strike_through) {
    return;
  }
  ops.insert(ops.end(), {
      static_cast<std::uint32_t>(PaintOp::SetSolidFill),
      PackColorRgb(style.foreground),
      PackColorAlpha10k(style.foreground),
  });
  if (underline) {
    ops.push_back(static_cast<std::uint32_t>(PaintOp::FillRect));
    floats.insert(floats.end(), {
        x,
        baseline + metrics.underline_position - metrics.underline_thickness * 0.5F,
        width,
        metrics.underline_thickness,
    });
  }
  if (strike_through) {
    ops.push_back(static_cast<std::uint32_t>(PaintOp::FillRect));
    floats.insert(floats.end(), {
        x,
        baseline - metrics.strike_through_position - metrics.strike_through_thickness * 0.5F,
        width,
        metrics.strike_through_thickness,
    });
  }
}

void AddRoundedRect(val& context, Rect rect, CornerRadii radii) {
  if (radii == CornerRadii{}) {
    context.call<void>("rect", rect.x, rect.y, rect.width, rect.height);
    return;
  }
  const float right = rect.x + rect.width;
  const float bottom = rect.y + rect.height;
  const auto [tl, tr, br, bl] = radii;
  context.call<void>("moveTo", rect.x + tl, rect.y);
  context.call<void>("lineTo", right - tr, rect.y);
  context.call<void>("arcTo", right, rect.y, right, rect.y + tr, tr);
  context.call<void>("lineTo", right, bottom - br);
  context.call<void>("arcTo", right, bottom, right - br, bottom, br);
  context.call<void>("lineTo", rect.x + bl, bottom);
  context.call<void>("arcTo", rect.x, bottom, rect.x, bottom - bl, bl);
  context.call<void>("lineTo", rect.x, rect.y + tl);
  context.call<void>("arcTo", rect.x, rect.y, rect.x + tl, rect.y, tl);
  context.call<void>("closePath");
}

void AddPath(val& context, const Path& path) {
  for (const PathElement& element : InternalAccess::Elements(path)) {
    switch (element.verb) {
    case PathVerb::MoveTo:
      context.call<void>("moveTo", element.points[0].x, element.points[0].y);
      break;
    case PathVerb::LineTo:
      context.call<void>("lineTo", element.points[0].x, element.points[0].y);
      break;
    case PathVerb::QuadraticTo:
      context.call<void>(
          "quadraticCurveTo",
          element.points[0].x,
          element.points[0].y,
          element.points[1].x,
          element.points[1].y
      );
      break;
    case PathVerb::CubicTo:
      context.call<void>(
          "bezierCurveTo",
          element.points[0].x,
          element.points[0].y,
          element.points[1].x,
          element.points[1].y,
          element.points[2].x,
          element.points[2].y
      );
      break;
    case PathVerb::Close:
      context.call<void>("closePath");
      break;
    }
  }
}

FontMetrics ResolveWebFontMetrics(const val& context, const Font& font, const std::string& css_font) {
  float bounds[2]{font.Size() * 0.8F, font.Size() * 0.2F};
  MeasureWebFontMetrics(context.as_handle(), css_font.c_str(), bounds);
  const float ascent = bounds[0];
  const float descent = bounds[1];
  const float leading = std::max(0.0F, font.Size() * 1.2F - ascent - descent);
  return {
      ascent,
      descent,
      leading,
      std::max(1.0F, font.Size() * 0.1F),
      std::max(1.0F, font.Size() / 14.0F),
      ascent * 0.4F,
      std::max(1.0F, font.Size() / 14.0F),
  };
}

std::vector<TextOffset> BrowserGraphemeBoundaries(std::string_view text, std::string_view locale) {
  const std::optional<TextOffset> utf16_length = Utf16Length(text);
  if (!utf16_length.has_value()) {
    return GraphemeBoundaries(text);
  }
  const TextOffset length = *utf16_length;
  if (length == 0) {
    return {0};
  }
  if (length <= static_cast<TextOffset>(std::numeric_limits<std::uint32_t>::max() - 2U)) {
    std::vector<std::uint32_t> raw_offsets(static_cast<std::size_t>(length) + 2U);
    const std::string locale_storage(locale);
    const int count = SegmentWebGraphemes(
        text.data(),
        text.size(),
        locale.empty() ? nullptr : locale_storage.c_str(),
        raw_offsets.data(),
        static_cast<std::uint32_t>(raw_offsets.size())
    );
    if (count > 0) {
      std::vector<TextOffset> result(static_cast<std::size_t>(count));
      for (int index = 0; index < count; ++index) {
        result[static_cast<std::size_t>(index)] = static_cast<TextOffset>(raw_offsets[static_cast<std::size_t>(index)]);
      }
      return result;
    }
  }
  return GraphemeBoundaries(text);
}

std::uint32_t RoundWebBackingExtent(float logical_extent, float display_scale) noexcept {
  const double scaled = static_cast<double>(logical_extent) * static_cast<double>(display_scale);
  if (!std::isfinite(scaled) || scaled <= 1.0) {
    return 1U;
  }
  constexpr double max_extent = static_cast<double>(std::numeric_limits<std::uint32_t>::max());
  if (scaled >= max_extent) {
    return std::numeric_limits<std::uint32_t>::max();
  }
  return static_cast<std::uint32_t>(std::llround(scaled));
}

// Only the live window's base canvas fills an opaque background every frame; offscreen snapshots and PlatformView
// overlay slices must retain an alpha channel. An opaque surface enables LCD subpixel text antialiasing on Windows.
val AcquireCanvas2DContext(const val& canvas, bool opaque) {
  if (opaque) {
    val options = val::object();
    options.set("alpha", false);
    val context = canvas.call<val>("getContext", std::string("2d"), options);
    if (!context.isNull() && !context.isUndefined()) {
      return context;
    }
  }
  return canvas.call<val>("getContext", std::string("2d"));
}

} // namespace

class WebTextLayout final : public TextLayoutBackend {
public:
  struct CaretStop {
    TextOffset offset = 0;
    float advance = 0.0F;
  };

  struct Line {
    TextOffset start = 0;
    TextOffset end = 0;
    float width = 0.0F;
    float baseline = 0.0F;
    float top = 0.0F;
    float height = 0.0F;
    mutable std::vector<CaretStop> carets;
  };

  WebTextLayout(WebRenderer& renderer, val context, const AttributedText& text, Font font, LineHeight line_height,
      float max_width, TextLayoutOptions options, bool caret_geometry = true)
      : context_(std::move(context)), text_(text), font_(std::move(font)), line_height_(line_height),
        options_(std::move(options)), max_width_(max_width) {
    direction_ = ResolveWebTextDirection(text_.PlainText(), options_.shaping.direction);
    font_metrics_ = renderer.Metrics(font_);
    // Geometry depends on effective font runs, not color or link boundaries; merge equal-font neighbors first.
    for (const auto& run : ResolveTextRuns(text_, TextStyle{.font = font_})) {
      if (!run.inline_object && !font_runs_.empty() && !font_runs_.back().resolved.inline_object &&
          font_runs_.back().resolved.style.font == run.style.font) {
        font_runs_.back().resolved.range.end = run.range.end;
      } else if (run.inline_object) {
        font_runs_.push_back({run, {}, {}});
      } else {
        font_runs_.push_back({run, CssFont(run.style.font), renderer.Metrics(run.style.font)});
      }
    }
    BuildBoundaries();
    ConfigureContext(context_);
    BuildLines(max_width_, caret_geometry);
    active_css_font_ = nullptr;
    // Geometry is materialized during construction and must not depend on later changes to the shared Canvas state.
    context_ = val::undefined();
  }

  bool Matches(const AttributedText& text, const Font& font, LineHeight line_height, float max_width,
               const TextLayoutOptions& options) const noexcept {
    return options_ == options && max_width_ == max_width && line_height_ == line_height &&
           TextLayoutInputsEqual(text_, font_, text, font);
  }

  Size Measure() const override {
    return metrics_.size;
  }

  TextPosition HitTest(Point point) const override {
    if (lines_.empty()) {
      return {};
    }
    std::size_t line_index = 0;
    while (line_index + 1 < lines_.size() && point.y >= lines_[line_index].top + lines_[line_index].height) {
      ++line_index;
    }
    const Line& line = lines_[line_index];
    const float local_x = point.x - LineOffset(line);
    if (local_x <= 0.0F) {
      return {direction_ == TextDirection::RightToLeft ? line.end : line.start, TextAffinity::Downstream};
    }
    if (local_x >= line.width) {
      return {direction_ == TextDirection::RightToLeft ? line.start : line.end, TextAffinity::Upstream};
    }
    const float logical_x = direction_ == TextDirection::RightToLeft ? line.width - local_x : local_x;

    for (std::size_t index = 1; index < line.carets.size(); ++index) {
      const CaretStop& previous = line.carets[index - 1];
      const CaretStop& current = line.carets[index];
      if (logical_x < (previous.advance + current.advance) * 0.5F) {
        return {previous.offset, TextAffinity::Downstream};
      }
    }
    return {line.end, TextAffinity::Upstream};
  }

  Rect CaretRect(TextOffset offset, TextAffinity affinity) const override {
    if (lines_.empty()) {
      return {};
    }
    const Line& line = LineForOffset(offset, affinity);
    const TextOffset bounded = std::clamp(offset, line.start, line.end);
    float x = LineAdvance(line, bounded);
    if (direction_ == TextDirection::RightToLeft) {
      x = line.width - x;
    }
    return {LineOffset(line) + x, LineTop(line), 1.0F, line.height};
  }

  std::vector<Rect> RangeRects(TextRange range) const override {
    std::vector<Rect> result;
    if (!range.IsValid() || range.IsCollapsed()) {
      return result;
    }
    for (const Line& line : lines_) {
      const TextOffset start = std::max(range.start, line.start);
      const TextOffset end = std::min(range.end, line.end);
      if (start >= end) {
        continue;
      }
      float left = LineAdvance(line, start);
      float right = LineAdvance(line, end);
      if (direction_ == TextDirection::RightToLeft) {
        left = line.width - left;
        right = line.width - right;
      }
      if (left > right) {
        std::swap(left, right);
      }
      result.push_back({LineOffset(line) + left, LineTop(line), right - left, line.height});
    }
    return result;
  }

  TextOffset PreviousCaretOffset(TextOffset offset) const override {
    const auto found = std::lower_bound(boundaries_.begin(), boundaries_.end(), offset);
    return found == boundaries_.begin() ? 0 : *std::prev(found);
  }

  TextOffset NextCaretOffset(TextOffset offset) const override {
    const auto found = std::upper_bound(boundaries_.begin(), boundaries_.end(), offset);
    return found == boundaries_.end() ? boundaries_.back() : *found;
  }

  const std::vector<Line>& Lines() const noexcept {
    return lines_;
  }

  std::vector<TextLineMetrics> LineMetrics() const override {
    std::vector<TextLineMetrics> result;
    result.reserve(lines_.size());
    for (const Line& line : lines_) {
      result.push_back({{line.start, line.end}, {LineOffset(line), line.top, line.width, line.height}, line.baseline});
    }
    return result;
  }

  const TextLayoutMetrics& Metrics() const noexcept {
    return metrics_;
  }

  float LineOffset(const Line& line) const noexcept {
    switch (options_.align) {
    case TextAlign::Leading:
      return direction_ == TextDirection::RightToLeft ? alignment_width_ - line.width : 0.0F;
    case TextAlign::Center:
      return (alignment_width_ - line.width) * 0.5F;
    case TextAlign::Trailing:
      return direction_ == TextDirection::RightToLeft ? 0.0F : alignment_width_ - line.width;
    }
    return 0.0F;
  }

  TextDirection Direction() const noexcept {
    return direction_;
  }

  // This Canvas fallback mirrors whole RTL lines; it does not implement mixed-bidi visual run reordering.
  Rect FragmentRect(const Line& line, TextRange range) const noexcept {
    return FragmentRect(line, LineAdvance(line, range.start), LineAdvance(line, range.end));
  }

  Rect PaintFragmentRect(val& context, const Line& line, TextRange range) const {
    const float left = PaintAdvance(context, line, range.start);
    const float right = PaintAdvance(context, line, range.end);
    return FragmentRect(line, left, right);
  }

  std::size_t RetainedBytes() const noexcept {
    std::size_t bytes = sizeof(*this) + ParagraphCacheCost(text_) + boundaries_.size() * sizeof(TextOffset);
    bytes += font_runs_.size() * sizeof(FontRun) + lines_.size() * sizeof(Line);
    for (const FontRun& run : font_runs_) {
      bytes += run.css_font.capacity();
    }
    // Charge possible advances and vector capacity up front, even when drawing fills only a few offsets.
    bytes += 2 * (boundaries_.size() + 2 * lines_.size()) * sizeof(CaretStop);
    return bytes;
  }

private:
  struct FontRun {
    ResolvedTextRun resolved;
    std::string css_font;
    FontMetrics metrics;
  };
  Rect FragmentRect(const Line& line, float left, float right) const noexcept {
    if (direction_ == TextDirection::RightToLeft) {
      left = line.width - left;
      right = line.width - right;
    }
    return {LineOffset(line) + std::min(left, right), line.top, std::abs(right - left), line.height};
  }

  void ConfigureContext(val& context) const {
    ConfigureWebTextContext(
        context.as_handle(),
        CssDirection(direction_),
        options_.shaping.locale.empty() ? "inherit" : options_.shaping.locale.c_str()
    );
  }

  void BuildBoundaries() {
    boundaries_ = BrowserGraphemeBoundaries(text_.PlainText(), options_.shaping.locale);
    if (!text_.InlineObjects().empty()) {
      for (const auto& object : text_.InlineObjects()) {
        boundaries_.push_back(object.offset);
        boundaries_.push_back(object.offset + 1);
      }
      std::ranges::sort(boundaries_);
      boundaries_.erase(std::ranges::unique(boundaries_).begin(), boundaries_.end());
    }
  }

  // Shape each font-run prefix as a unit; adding isolated character widths would lose contextual advances.
  float Width(val& context, TextOffset start, TextOffset end, bool preserve_state = false) const {
    if (start >= end) {
      return 0.0F;
    }
    float width = 0.0F;
    const char* direction_css = preserve_state ? CssDirection(direction_) : nullptr;
    const char* lang_css =
        preserve_state ? (options_.shaping.locale.empty() ? "inherit" : options_.shaping.locale.c_str()) : nullptr;
    auto run = std::lower_bound(font_runs_.begin(), font_runs_.end(), start,
        [](const FontRun& item, TextOffset offset) { return item.resolved.range.end <= offset; });
    for (; run != font_runs_.end() && run->resolved.range.start < end; ++run) {
      if (run->resolved.inline_object) {
        width += run->resolved.inline_object->width;
        continue;
      }
      const char* font_ptr = run->css_font.c_str();
      if (!preserve_state) {
        if (active_css_font_ != nullptr && *active_css_font_ == run->css_font) {
          font_ptr = nullptr;
        } else {
          active_css_font_ = &run->css_font;
        }
      }
      const TextRange range{std::max(start, run->resolved.range.start), std::min(end, run->resolved.range.end)};
      const std::string slice = text_.TextInRange(range);
      width += MeasureWebTextWidth(
          context.as_handle(),
          font_ptr,
          direction_css,
          lang_css,
          slice.data(),
          slice.size(),
          preserve_state ? 1 : 0
      );
    }
    return width;
  }

  void BuildLines(float max_width, bool caret_geometry) {
    const TextOffset length = boundaries_.back();
    const bool constrained = std::isfinite(max_width);
    if (constrained && max_width <= 0.0F) {
      metrics_ = {};
      return;
    }

    if (!caret_geometry) {
      BuildLinesFast(max_width, constrained);
    } else {
      TextOffset line_start = 0;
      TextOffset last_break = -1;
      TextOffset previous = 0;
      // Prefix advances belong to the current line_start and must be discarded whenever a line break moves it.
      std::vector<CaretStop> prefixes;
      const auto objects = text_.InlineObjects();
      auto object = objects.begin();
      for (std::size_t index = 1; index < boundaries_.size(); ++index) {
        TextOffset boundary = boundaries_[index];
        const std::string cluster = text_.TextInRange({previous, boundary});
        if (IsWebHardLineBreak(cluster)) {
          // Scalar fallback may split CRLF; consume it as one hard break without normalizing source offsets.
          if (cluster == "\r" && index + 1 < boundaries_.size() &&
              text_.TextInRange({boundary, boundaries_[index + 1]}) == "\n") {
            boundary = boundaries_[++index];
          }
          AddLine(line_start, previous, prefixes, caret_geometry);
          prefixes.clear();
          line_start = boundary;
          last_break = -1;
          previous = boundary;
          continue;
        }
        const bool is_object = object != objects.end() && object->offset == previous;
        if (constrained && options_.wrap == TextWrap::Word && line_start < previous) {
          const float width = Width(context_, line_start, boundary);
          prefixes.push_back({boundary, width});
          if (width > max_width) {
            const TextOffset end = !is_object && last_break > line_start ? last_break : previous;
            AddLine(line_start, end, prefixes, caret_geometry);
            prefixes.clear();
            line_start = end;
            last_break = -1;
            // Reconsider the remaining clusters with advances and break opportunities relative to the new line.
            const auto next = std::lower_bound(boundaries_.begin(), boundaries_.begin() + index, end);
            index = static_cast<std::size_t>(next - boundaries_.begin());
            previous = end;
            continue;
          }
        }
        if (is_object || cluster == " " || cluster == "\t" || cluster == "-") {
          last_break = boundary;
        }
        if (is_object) {
          ++object;
        }
        previous = boundary;
      }
      AddLine(line_start, length, prefixes, caret_geometry);
    }

    const float width =
        constrained && options_.wrap == TextWrap::Word ? std::min(max_width, widest_line_) : widest_line_;
    metrics_ = {
        {std::ceil(width), std::ceil(lines_.back().top + lines_.back().height)},
        lines_.empty() ? 0.0F : lines_.front().baseline,
        lines_.empty() ? 0.0F : lines_.back().baseline,
        lines_.size(),
    };
    alignment_width_ = constrained ? max_width : metrics_.size.width;
  }

  // Measurement and painting do not need per-cluster caret stops: probe whole hard-break segments first, step across
  // break tokens (including before and after inline objects so object overflow wraps at the object boundary), and
  // binary-search clusters only inside an overwide unbroken first token. Keep prefixes sorted by offset for AddLine.
  void BuildLinesFast(float max_width, bool constrained) {
    const auto objects = text_.InlineObjects();
    std::vector<CaretStop> prefixes;
    std::size_t seg_start_idx = 0;
    while (true) {
      std::size_t seg_end_idx = seg_start_idx;
      std::size_t next_seg_start_idx = boundaries_.size();
      bool has_hard_break = false;
      while (seg_end_idx + 1 < boundaries_.size()) {
        const TextOffset prev_offset = boundaries_[seg_end_idx];
        const TextOffset next_offset = boundaries_[seg_end_idx + 1];
        const std::string cluster = text_.TextInRange({prev_offset, next_offset});
        if (IsWebHardLineBreak(cluster)) {
          has_hard_break = true;
          next_seg_start_idx = seg_end_idx + 1;
          if (cluster == "\r" && next_seg_start_idx + 1 < boundaries_.size() &&
              text_.TextInRange({next_offset, boundaries_[next_seg_start_idx + 1]}) == "\n") {
            ++next_seg_start_idx;
          }
          break;
        }
        ++seg_end_idx;
      }

      if (!constrained || options_.wrap != TextWrap::Word || seg_end_idx - seg_start_idx <= 1) {
        AddLine(boundaries_[seg_start_idx], boundaries_[seg_end_idx], prefixes, false);
        prefixes.clear();
      } else {
        std::size_t line_start_idx = seg_start_idx;
        while (line_start_idx < seg_end_idx) {
          if (seg_end_idx - line_start_idx <= 1) {
            AddLine(boundaries_[line_start_idx], boundaries_[seg_end_idx], prefixes, false);
            prefixes.clear();
            break;
          }
          const TextOffset line_start = boundaries_[line_start_idx];
          const float seg_width = Width(context_, line_start, boundaries_[seg_end_idx]);
          InsertPrefix(prefixes, boundaries_[seg_end_idx], seg_width);
          if (seg_width <= max_width) {
            AddLine(line_start, boundaries_[seg_end_idx], prefixes, false);
            prefixes.clear();
            break;
          }

          TextOffset last_break = -1;
          std::size_t tok_start_idx = line_start_idx;
          while (tok_start_idx < seg_end_idx) {
            std::size_t tok_end_idx = tok_start_idx;
            bool tok_is_object = false;
            bool tok_sets_break = false;
            if (HasInlineObjectAt(objects, boundaries_[tok_start_idx])) {
              tok_end_idx = tok_start_idx + 1;
              tok_is_object = true;
              tok_sets_break = true;
            } else {
              std::size_t cursor = tok_start_idx;
              while (cursor < seg_end_idx) {
                if (cursor > tok_start_idx && HasInlineObjectAt(objects, boundaries_[cursor])) {
                  break;
                }
                const std::string cluster = text_.TextInRange({boundaries_[cursor], boundaries_[cursor + 1]});
                ++cursor;
                if (cluster == " " || cluster == "\t" || cluster == "-") {
                  tok_sets_break = true;
                  break;
                }
              }
              tok_end_idx = cursor;
            }

            if (tok_end_idx == line_start_idx + 1) {
              if (tok_sets_break) {
                last_break = boundaries_[tok_end_idx];
              }
              tok_start_idx = tok_end_idx;
              continue;
            }

            const float tok_width = LookupOrMeasurePrefix(prefixes, line_start, boundaries_[tok_end_idx]);
            if (tok_width <= max_width) {
              if (tok_sets_break) {
                last_break = boundaries_[tok_end_idx];
              }
              tok_start_idx = tok_end_idx;
              continue;
            }

            std::size_t end_idx = line_start_idx + 1;
            if (!tok_is_object && last_break > line_start) {
              const auto found = std::lower_bound(
                  boundaries_.begin() + static_cast<std::ptrdiff_t>(line_start_idx),
                  boundaries_.begin() + static_cast<std::ptrdiff_t>(tok_end_idx),
                  last_break
              );
              end_idx = static_cast<std::size_t>(found - boundaries_.begin());
            } else if (tok_is_object) {
              end_idx = tok_start_idx;
            } else {
              std::size_t low = std::max(tok_start_idx + 1, line_start_idx + 2);
              std::size_t high = tok_end_idx;
              while (low < high) {
                const std::size_t mid = low + (high - low) / 2;
                if (LookupOrMeasurePrefix(prefixes, line_start, boundaries_[mid]) > max_width) {
                  high = mid;
                } else {
                  low = mid + 1;
                }
              }
              end_idx = low - 1;
            }

            AddLine(line_start, boundaries_[end_idx], prefixes, false);
            prefixes.clear();
            line_start_idx = end_idx;
            break;
          }
        }
      }

      if (!has_hard_break) {
        break;
      }
      seg_start_idx = next_seg_start_idx;
    }
  }

  static bool HasInlineObjectAt(std::span<const TextInlineObject> objects, TextOffset offset) noexcept {
    if (objects.empty()) {
      return false;
    }
    const auto found = std::lower_bound(objects.begin(), objects.end(), offset,
        [](const TextInlineObject& item, TextOffset target) { return item.offset < target; });
    return found != objects.end() && found->offset == offset;
  }

  static void InsertPrefix(std::vector<CaretStop>& prefixes, TextOffset offset, float advance) {
    const auto found = std::lower_bound(prefixes.begin(), prefixes.end(), offset,
        [](const CaretStop& stop, TextOffset target) { return stop.offset < target; });
    if (found == prefixes.end() || found->offset != offset) {
      prefixes.insert(found, {offset, advance});
    }
  }

  float LookupOrMeasurePrefix(std::vector<CaretStop>& prefixes, TextOffset start, TextOffset offset) const {
    const auto found = std::lower_bound(prefixes.begin(), prefixes.end(), offset,
        [](const CaretStop& stop, TextOffset target) { return stop.offset < target; });
    if (found != prefixes.end() && found->offset == offset) {
      return found->advance;
    }
    const float advance = Width(context_, start, offset);
    prefixes.insert(found, {offset, advance});
    return advance;
  }

  void AddLine(TextOffset start, TextOffset end, const std::vector<CaretStop>& prefixes, bool caret_geometry) {
    // Wrapping already measured these prefixes; reuse them for line width and caret positions instead of reshaping.
    const auto advance = [&](TextOffset offset) {
      const auto found = std::lower_bound(prefixes.begin(), prefixes.end(), offset,
          [](const CaretStop& stop, TextOffset target) { return stop.offset < target; });
      return found != prefixes.end() && found->offset == offset ? found->advance : Width(context_, start, offset);
    };
    const float width = advance(end);
    float ascent = font_metrics_.ascent + font_metrics_.leading * 0.5F;
    float descent = font_metrics_.descent + font_metrics_.leading * 0.5F;
    auto run = std::lower_bound(font_runs_.begin(), font_runs_.end(), start,
        [](const FontRun& item, TextOffset offset) { return item.resolved.range.end <= offset; });
    for (; run != font_runs_.end() && run->resolved.range.start < end; ++run) {
      if (run->resolved.inline_object) {
        ascent = std::max(ascent, run->resolved.inline_object->ascent);
        descent = std::max(descent, run->resolved.inline_object->descent);
        continue;
      }
      ascent = std::max(ascent, run->metrics.ascent + run->metrics.leading * 0.5F);
      descent = std::max(descent, run->metrics.descent + run->metrics.leading * 0.5F);
    }
    const float natural_height = std::max(1.0F, ascent + descent);
    const auto resolved_line = ResolveHalfLeading(natural_height, ascent, line_height_, font_.Size());
    const float top = lines_.empty() ? 0.0F : lines_.back().top + lines_.back().height;
    lines_.push_back({start, end, width, top + resolved_line.baseline_offset, top, resolved_line.height, {}});
    Line& line = lines_.back();
    line.carets.push_back({start, 0.0F});
    if (caret_geometry) {
      auto boundary = std::upper_bound(boundaries_.begin(), boundaries_.end(), start);
      for (; boundary != boundaries_.end() && *boundary < end; ++boundary) {
        line.carets.push_back({*boundary, advance(*boundary)});
      }
    } else {
      // Keep advances already computed for wrapping. Drawing measures any missing fragment boundaries.
      for (const auto& prefix : prefixes) {
        if (start < prefix.offset && prefix.offset < end) {
          line.carets.push_back(prefix);
        }
      }
    }
    if (end != start) {
      line.carets.push_back({end, width});
    }
    widest_line_ = std::max(widest_line_, width);
  }

  float LineTop(const Line& line) const noexcept {
    return line.top;
  }

  float PaintAdvance(val& context, const Line& line, TextOffset offset) const {
    const auto boundary = std::upper_bound(boundaries_.begin(), boundaries_.end(), offset);
    const auto aligned = std::clamp(*std::prev(boundary), line.start, line.end);
    const auto found = std::lower_bound(line.carets.begin(), line.carets.end(), aligned,
        [](const CaretStop& stop, TextOffset target) { return stop.offset < target; });
    if (found != line.carets.end() && found->offset == aligned) {
      return found->advance;
    }
    const float advance = Width(context, line.start, aligned, true);
    line.carets.insert(found, {aligned, advance});
    return advance;
  }

  float LineAdvance(const Line& line, TextOffset offset) const noexcept {
    const auto found =
        std::lower_bound(line.carets.begin(), line.carets.end(), offset, [](const CaretStop& stop, TextOffset target) {
          return stop.offset < target;
        });
    if (found == line.carets.end()) {
      return line.width;
    }
    if (found == line.carets.begin() || found->offset == offset) {
      return found->advance;
    }
    return std::prev(found)->advance;
  }

  const Line& LineForOffset(TextOffset offset, TextAffinity affinity) const {
    for (std::size_t index = 0; index < lines_.size(); ++index) {
      const Line& line = lines_[index];
      if (offset > line.start && offset < line.end) {
        return line;
      }
      if (offset == line.start) {
        if (index == 0 || affinity == TextAffinity::Downstream || lines_[index - 1].end != offset) {
          return line;
        }
        return lines_[index - 1];
      }
      if (offset == line.end) {
        if (affinity == TextAffinity::Downstream && index + 1 < lines_.size() && lines_[index + 1].start == offset) {
          return lines_[index + 1];
        }
        return line;
      }
    }
    return offset < lines_.front().start ? lines_.front() : lines_.back();
  }

  mutable val context_;
  mutable const std::string* active_css_font_ = nullptr;
  AttributedText text_;
  std::vector<FontRun> font_runs_;
  Font font_;
  LineHeight line_height_{};
  TextLayoutOptions options_;
  TextDirection direction_ = TextDirection::LeftToRight;
  FontMetrics font_metrics_;
  TextLayoutMetrics metrics_;
  float widest_line_ = 0.0F;
  float alignment_width_ = 0.0F;
  float max_width_ = 0.0F;
  std::vector<TextOffset> boundaries_;
  std::vector<Line> lines_;
};

struct WebRenderer::CachedExternalTexture {
  ~CachedExternalTexture() {
    CloseWebVideoFrame(frame);
  }

  std::weak_ptr<web::VideoFrameTexture> texture;
  val frame = val::undefined();
  std::uint64_t revision = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t draw_epoch = std::numeric_limits<std::uint64_t>::max();
};

struct WebRenderer::CachedFontMetrics {
  Font font;
  std::string css_font;
  FontMetrics metrics;
};

void ResetWebFonts() {
  EM_ASM({
    const fonts = Module.huxerUIFontFaces;
    delete Module.huxerUIFontFaces;
    if (fonts) for (const entry of fonts.values()) {
      if (entry.font) document.fonts.delete(entry.font);
    }
  });
  WebFontOwners().clear();
}

WebViewportMetrics ResolveWebViewportMetrics(Size viewport, float display_scale, std::uint32_t device_pixel_width,
                                             std::uint32_t device_pixel_height) noexcept {
  const float width = std::isfinite(viewport.width) ? std::max(0.0F, viewport.width) : 0.0F;
  const float height = std::isfinite(viewport.height) ? std::max(0.0F, viewport.height) : 0.0F;
  const float scale = std::isfinite(display_scale) ? std::max(1.0F, display_scale) : 1.0F;
  if (width <= 0.0F || height <= 0.0F) {
    return {
        .viewport = {width, height},
        .display_scale = scale,
        .pixel_width = 0,
        .pixel_height = 0,
        .scale_x = static_cast<double>(scale),
        .scale_y = static_cast<double>(scale),
    };
  }
  const std::uint32_t resolved_width =
      device_pixel_width > 0 ? device_pixel_width : RoundWebBackingExtent(width, scale);
  const std::uint32_t resolved_height =
      device_pixel_height > 0 ? device_pixel_height : RoundWebBackingExtent(height, scale);
  return {
      .viewport = {width, height},
      .display_scale = scale,
      .pixel_width = resolved_width,
      .pixel_height = resolved_height,
      .scale_x = static_cast<double>(resolved_width) / static_cast<double>(width),
      .scale_y = static_cast<double>(resolved_height) / static_cast<double>(height),
  };
}

WebRenderer::WebRenderer(std::uintptr_t session_id, val canvas)
    : canvas_(std::move(canvas)), base_context_(AcquireCanvas2DContext(canvas_, session_id != 0)),
      context_(base_context_), session_id_(session_id) {
  if (context_.isNull() || context_.isUndefined()) {
    throw std::runtime_error("HuxerUI Web Canvas 2D context is unavailable");
  }
}
WebRenderer::~WebRenderer() = default;

void WebRenderer::SetViewport(Size viewport, float display_scale, std::uint32_t pixel_width,
                              std::uint32_t pixel_height) {
  const WebViewportMetrics resolved = ResolveWebViewportMetrics(viewport, display_scale, pixel_width, pixel_height);
  viewport_ = resolved.viewport;
  display_scale_ = resolved.display_scale;
  pixel_width_ = resolved.pixel_width;
  pixel_height_ = resolved.pixel_height;
  scale_x_ = resolved.scale_x;
  scale_y_ = resolved.scale_y;
  // ResizeObserver fires after requestAnimationFrame and before browser compositing; deferring canvas.width/height
  // updates until DrawTarget paints prevents an {alpha: false} canvas from flashing opaque black until the next rAF.
  has_viewport_size_ = true;
  force_redraw_ = true;
}

void WebRenderer::Invalidate() noexcept {
  force_redraw_ = true;
}

void WebRenderer::InvalidateTextMetrics() noexcept {
  measured_paragraphs_.clear();
  drawn_paragraphs_.clear();
  font_metrics_.clear();
  paragraph_bytes_ = 0;
  drawn_paragraph_bytes_ = 0;
  Invalidate();
}

bool WebRenderer::TakeInvalidation() noexcept {
  return std::exchange(force_redraw_, false);
}

void WebRenderer::BeginFrame() {
  PruneWebFonts();
  if (external_texture_draw_epoch_ == std::numeric_limits<std::uint64_t>::max()) {
    external_texture_draw_epoch_ = 0;
    for (const std::unique_ptr<CachedExternalTexture>& entry : external_textures_) {
      entry->draw_epoch = std::numeric_limits<std::uint64_t>::max();
    }
  } else {
    ++external_texture_draw_epoch_;
  }

  std::erase_if(external_textures_, [](const std::unique_ptr<CachedExternalTexture>& entry) {
    const std::shared_ptr<web::VideoFrameTexture> texture = entry->texture.lock();
    return !texture || !texture->IsActive();
  });
}

const val* WebRenderer::FrameFor(const std::shared_ptr<ExternalTexture>& texture) {
  const std::shared_ptr<web::VideoFrameTexture> video_frame_texture =
      std::dynamic_pointer_cast<web::VideoFrameTexture>(texture);
  if (!video_frame_texture) {
    throw std::logic_error("HuxerUI external texture is incompatible with the Web renderer");
  }
  auto cached = std::find_if(
      external_textures_.begin(), external_textures_.end(), [&video_frame_texture](const auto& entry) {
        return entry->texture.lock() == video_frame_texture;
      }
  );
  if (cached == external_textures_.end()) {
    auto entry = std::make_unique<CachedExternalTexture>();
    entry->texture = video_frame_texture;
    external_textures_.push_back(std::move(entry));
    cached = std::prev(external_textures_.end());
  }
  CachedExternalTexture& entry = **cached;
  if (entry.draw_epoch != external_texture_draw_epoch_) {
    entry.draw_epoch = external_texture_draw_epoch_;
    const std::uint64_t revision = video_frame_texture->Revision();
    if (entry.revision != revision) {
      entry.revision = revision;
      val pending = video_frame_texture->AcquireFrame();
      if (!pending.isNull() && !pending.isUndefined()) {
        CloseWebVideoFrame(entry.frame);
        entry.frame = std::move(pending);
      }
    }
  }
  return entry.frame.isNull() || entry.frame.isUndefined() ? nullptr : &entry.frame;
}

FontMetrics WebRenderer::CachedMetrics(const Font& font) {
  // Custom fonts switch CssFont() from the fallback stack to huxerui_font_<id> once FontFace loading resolves.
  const std::string css_font = CssFont(font);
  for (const CachedFontMetrics& entry : font_metrics_) {
    if (entry.font == font && entry.css_font == css_font) {
      return entry.metrics;
    }
  }
  if (font_metrics_.size() >= 128) {
    font_metrics_.erase(font_metrics_.begin());
  }
  const FontMetrics resolved = ResolveWebFontMetrics(base_context_, font, css_font);
  font_metrics_.push_back({font, css_font, resolved});
  return resolved;
}

std::shared_ptr<WebTextLayout> WebRenderer::ParagraphFor(const AttributedText& text, const TextStyle& style,
    float max_width, const TextLayoutOptions& options, bool drawing) {
  auto shaping = options;
  shaping.vertical_align = TextVerticalAlign::Top;
  const auto matches = [&](const auto& layout) {
    return layout->Matches(text, style.font, style.line_height, max_width, shaping);
  };
  const auto drawn = std::find_if(drawn_paragraphs_.begin(), drawn_paragraphs_.end(), matches);
  if (drawn != drawn_paragraphs_.end()) {
    return *drawn;
  }
  const auto measured = std::find_if(measured_paragraphs_.begin(), measured_paragraphs_.end(), matches);
  if (measured != measured_paragraphs_.end()) {
    auto paragraph = *measured;
    if (drawing) {
      drawn_paragraphs_.push_back(paragraph);
      drawn_paragraph_bytes_ += paragraph->RetainedBytes();
      measured_paragraphs_.erase(measured);
    }
    return paragraph;
  }

  auto paragraph = std::make_shared<WebTextLayout>(
      *this, context_, text, style.font, style.line_height, max_width, std::move(shaping), false);
  constexpr std::size_t maximum_paragraphs = 256;
  const auto bytes = paragraph->RetainedBytes();
  if (bytes > paragraph_cache_budget || (!drawing &&
      (drawn_paragraphs_.size() >= maximum_paragraphs || drawn_paragraph_bytes_ + bytes > paragraph_cache_budget))) {
    return paragraph;
  }
  while (measured_paragraphs_.size() + drawn_paragraphs_.size() >= maximum_paragraphs ||
         paragraph_bytes_ + bytes > paragraph_cache_budget) {
    auto& entries = measured_paragraphs_.empty() ? drawn_paragraphs_ : measured_paragraphs_;
    const auto removed = entries.front()->RetainedBytes();
    paragraph_bytes_ -= removed;
    if (measured_paragraphs_.empty()) {
      drawn_paragraph_bytes_ -= removed;
    }
    entries.erase(entries.begin());
  }
  (drawing ? drawn_paragraphs_ : measured_paragraphs_).push_back(paragraph);
  paragraph_bytes_ += bytes;
  if (drawing) {
    drawn_paragraph_bytes_ += bytes;
  }
  return paragraph;
}

FontMetrics WebRenderer::Metrics(const Font& font) {
  return CachedMetrics(font);
}

TextRunMetrics
WebRenderer::MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options) {
  const FontMetrics metrics = CachedMetrics(style.font);
  const std::string css_font = CssFont(style.font);
  const char* direction_css = CssDirection(ResolveWebTextDirection(text, options.direction));
  const char* lang_css = options.locale.empty() ? "inherit" : options.locale.c_str();
  float raw[5]{0.0F, 0.0F, 0.0F, metrics.ascent, metrics.descent};
  MeasureWebTextRun(context_.as_handle(), css_font.c_str(), direction_css, lang_css, text.data(), text.size(), raw);
  const float advance = raw[0];
  const float left = raw[1];
  const float right = raw[2];
  const float ascent = raw[3];
  const float descent = raw[4];
  Rect visual_bounds{-left, -ascent, left + right, ascent + descent};
  const auto include_decoration = [&](float center, float thickness) {
    const float top = center - thickness * 0.5F;
    const float bottom = center + thickness * 0.5F;
    const float left_edge = std::min(visual_bounds.x, 0.0F);
    const float right_edge = std::max(visual_bounds.x + visual_bounds.width, advance);
    const float top_edge = std::min(visual_bounds.y, top);
    const float bottom_edge = std::max(visual_bounds.y + visual_bounds.height, bottom);
    visual_bounds = {left_edge, top_edge, right_edge - left_edge, bottom_edge - top_edge};
  };
  if (HasTextDecoration(style.decoration, TextDecoration::Underline)) {
    include_decoration(metrics.underline_position, metrics.underline_thickness);
  }
  if (HasTextDecoration(style.decoration, TextDecoration::StrikeThrough)) {
    include_decoration(-metrics.strike_through_position, metrics.strike_through_thickness);
  }
  return {advance, visual_bounds, metrics};
}

TextLayoutMetrics WebRenderer::MeasureText(const AttributedText& text, const TextStyle& style, float max_width,
    const TextLayoutOptions& options) {
  if (std::isfinite(max_width) && max_width <= 0.0F) {
    return {};
  }
  auto metrics = ParagraphFor(text, style, max_width, options, false)->Metrics();
  // Constrain the public result without clipping the natural geometry used by hit testing and drawing.
  if (std::isfinite(max_width)) {
    metrics.size.width = std::min(metrics.size.width, std::max(0.0F, max_width));
  }
  return metrics;
}

std::unique_ptr<TextLayoutBackend> WebRenderer::CreatePlatformTextLayout(
    const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options) {
  return std::make_unique<WebTextLayout>(*this, context_, text, style.font, style.line_height, max_width, options);
}

struct WebRenderer::CommandRange {
  std::size_t first = 0;
  std::size_t end = 0;
  std::size_t cursor = 0;
  std::vector<BackdropBatch> batches{};
  std::size_t batch_index = 0;
  std::size_t draw_index = 0;
};

void WebRenderer::ResetCommandBuffer() {
  command_ops_.clear();
  command_floats_.clear();
  command_strings_.assign({'i', 'n', 'h', 'e', 'r', 'i', 't', '\0'});
  frame_fonts_.clear();
}

void WebRenderer::FlushCommands() {
  if (command_ops_.empty()) {
    return;
  }
  ++command_flush_count_;
  ExecuteWebPaintCommands(
      context_.as_handle(),
      command_ops_.data(),
      static_cast<std::uint32_t>(command_ops_.size()),
      command_floats_.empty() ? nullptr : command_floats_.data(),
      command_strings_.data(),
      scale_x_,
      scale_y_
  );
  ResetCommandBuffer();
}

std::uint32_t WebRenderer::InternFrameString(std::string_view value) {
  if (value.empty() || value == "inherit") {
    return 0U;
  }
  const auto offset = static_cast<std::uint32_t>(command_strings_.size());
  command_strings_.insert(command_strings_.end(), value.begin(), value.end());
  command_strings_.push_back('\0');
  return offset;
}

std::uint32_t WebRenderer::InternFrameFont(const Font& font) {
  std::string css_font = CssFont(font);
  for (const auto& [existing, offset] : frame_fonts_) {
    if (existing == css_font) {
      return offset;
    }
  }
  const std::uint32_t offset = InternFrameString(css_font);
  frame_fonts_.emplace_back(std::move(css_font), offset);
  return offset;
}

void WebRenderer::EncodeBrush(Rect bounds, const Brush& brush, bool stroke) {
  std::visit(
      [this, bounds, stroke](const auto& value) {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, Color>) {
          command_ops_.insert(command_ops_.end(), {
              static_cast<std::uint32_t>(stroke ? PaintOp::SetSolidStroke : PaintOp::SetSolidFill),
              PackColorRgb(value),
              PackColorAlpha10k(value),
          });
        } else if constexpr (std::same_as<Value, LinearGradient>) {
          const Transform2D transform = ResolveGradientTransform(bounds, value);
          command_ops_.insert(command_ops_.end(), {
              static_cast<std::uint32_t>(stroke ? PaintOp::SetLinearGradientStroke : PaintOp::SetLinearGradientFill),
              static_cast<std::uint32_t>(value.stops.size()),
          });
          command_floats_.insert(command_floats_.end(), {
              transform.m11, transform.m12, transform.m21, transform.m22,
              transform.translate_x, transform.translate_y,
              value.start.x, value.start.y, value.end.x, value.end.y,
          });
          for (const GradientStop& stop : value.stops) {
            command_ops_.insert(command_ops_.end(), {PackColorRgb(stop.color), PackColorAlpha10k(stop.color)});
            command_floats_.push_back(stop.offset);
          }
        } else {
          const Transform2D transform = ResolveGradientTransform(bounds, value);
          command_ops_.insert(command_ops_.end(), {
              static_cast<std::uint32_t>(stroke ? PaintOp::SetRadialGradientStroke : PaintOp::SetRadialGradientFill),
              static_cast<std::uint32_t>(value.stops.size()),
          });
          command_floats_.insert(command_floats_.end(), {
              transform.m11, transform.m12, transform.m21, transform.m22,
              transform.translate_x, transform.translate_y,
              value.center.x, value.center.y, value.radius.width,
          });
          for (const GradientStop& stop : value.stops) {
            command_ops_.insert(command_ops_.end(), {PackColorRgb(stop.color), PackColorAlpha10k(stop.color)});
            command_floats_.push_back(stop.offset);
          }
        }
      },
      brush.Get()
  );
}

void WebRenderer::EncodeStrokeStyle(const StrokeStyle& style) {
  command_ops_.insert(command_ops_.end(), {
      PackStrokeCapJoin(style),
      static_cast<std::uint32_t>(style.dash_pattern.size()),
  });
  command_floats_.insert(command_floats_.end(), {style.width, style.miter_limit, style.dash_offset});
  command_floats_.insert(command_floats_.end(), style.dash_pattern.begin(), style.dash_pattern.end());
}

void WebRenderer::EncodePath(const Path& path) {
  const auto& elements = InternalAccess::Elements(path);
  command_ops_.push_back(static_cast<std::uint32_t>(elements.size()));
  for (const PathElement& element : elements) {
    switch (element.verb) {
    case PathVerb::MoveTo:
      command_ops_.push_back(0U);
      command_floats_.insert(command_floats_.end(), {element.points[0].x, element.points[0].y});
      break;
    case PathVerb::LineTo:
      command_ops_.push_back(1U);
      command_floats_.insert(command_floats_.end(), {element.points[0].x, element.points[0].y});
      break;
    case PathVerb::QuadraticTo:
      command_ops_.push_back(2U);
      command_floats_.insert(command_floats_.end(), {
          element.points[0].x, element.points[0].y,
          element.points[1].x, element.points[1].y,
      });
      break;
    case PathVerb::CubicTo:
      command_ops_.push_back(3U);
      command_floats_.insert(command_floats_.end(), {
          element.points[0].x, element.points[0].y,
          element.points[1].x, element.points[1].y,
          element.points[2].x, element.points[2].y,
      });
      break;
    case PathVerb::Close:
      command_ops_.push_back(4U);
      break;
    }
  }
}

void WebRenderer::ReplayDrawing(const Drawing& drawing, CommandRange* range) {
  for (const PaintCommand& command : drawing.Commands()) {
    if (std::holds_alternative<PlacePlatformViewCommand>(command)) {
      continue;
    }
    const bool selected = range == nullptr || (range->cursor >= range->first && range->cursor < range->end);
    if (range != nullptr) {
      ++range->cursor;
    }
    if (!selected) {
      continue;
    }
    std::visit([this, &drawing, &command, range](const auto& value) {
      if constexpr (std::same_as<std::remove_cvref_t<decltype(value)>, DrawTextCommand>) {
        const auto* prepared = InternalAccess::TextLayoutForPaint(drawing, command);
        RenderCommand(value, prepared);
      } else if constexpr (std::same_as<std::remove_cvref_t<decltype(value)>, DrawBackdropCommand>) {
        if (range != nullptr) RenderBackdrop(value, *range);
      } else {
        RenderCommand(value);
      }
    }, command);
  }
}

void WebRenderer::RenderSceneNode(const RenderNode& node, CommandRange* range, bool apply_opacity) {
  const float opacity = std::clamp(node.opacity, 0.0F, 1.0F);
  if (!node.visible || opacity <= 0.0F) {
    return;
  }

  Rect sample;
  if (apply_opacity && opacity < 1.0F && range != nullptr) {
    const auto remaining = std::span{range->batches}.subspan(range->batch_index);
    sample = BackdropGroupBounds(node, remaining, static_cast<float>(scale_x_));
    if (scale_y_ != scale_x_) {
      const Rect sample_y = BackdropGroupBounds(node, remaining, static_cast<float>(scale_y_));
      if (!sample_y.IsEmpty()) {
        if (sample.IsEmpty()) {
          sample = sample_y;
        } else {
          const float left = std::min(sample.x, sample_y.x);
          const float top = std::min(sample.y, sample_y.y);
          const float right = std::max(sample.x + sample.width, sample_y.x + sample_y.width);
          const float bottom = std::max(sample.y + sample.height, sample_y.y + sample_y.height);
          sample = {left, top, right - left, bottom - top};
        }
      }
    }
    const float target_width = static_cast<float>(context_["canvas"]["width"].as<unsigned int>());
    const float target_height = static_cast<float>(context_["canvas"]["height"].as<unsigned int>());
    sample = sample.Intersection({0.0F, 0.0F, target_width, target_height});
  }
  if (!sample.IsEmpty()) {
    FlushCommands();
    val canvas = val::global("document").call<val>("createElement", std::string("canvas"));
    canvas.set("width", context_["canvas"]["width"]);
    canvas.set("height", context_["canvas"]["height"]);
    val parent = context_;
    context_ = canvas.call<val>("getContext", std::string("2d"));
    try {
      context_.call<void>("drawImage", parent["canvas"], sample.x, sample.y, sample.width, sample.height,
                          sample.x, sample.y, sample.width, sample.height);
      context_.call<void>("setTransform", parent.call<val>("getTransform"));
      RenderSceneNode(node, range, false);
      FlushCommands();
    } catch (...) {
      ResetCommandBuffer();
      context_ = std::move(parent);
      throw;
    }
    context_ = std::move(parent);
    CompositeBackdropGroup(context_.as_handle(), canvas.as_handle(), opacity,
                           sample.x, sample.y, sample.width, sample.height);
    return;
  }

  Transform2D transform = node.transform;
  transform.translate_x += node.offset.x;
  transform.translate_y += node.offset.y;
  const bool has_transform = !transform.IsIdentity();
  const bool has_opacity = apply_opacity && opacity < 1.0F;
  const bool needs_save = has_transform || has_opacity;
  if (needs_save) {
    command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Save));
    if (has_transform) {
      command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Transform));
      command_floats_.insert(command_floats_.end(), {
          transform.m11, transform.m12, transform.m21, transform.m22,
          transform.translate_x, transform.translate_y,
      });
    }
    if (has_opacity) {
      command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::MultiplyAlpha));
      command_floats_.push_back(opacity);
    }
  }

  ReplayDrawing(node.content, range);
  for (const RenderClip& clip : node.child_clips) {
    std::visit([this](const auto& command) { RenderCommand(command); }, clip);
  }
  if (!node.children_transform.IsIdentity()) {
    RenderCommand(PushTransformCommand{node.children_transform});
  }
  for (const RenderNode* child : node.children) {
    if (child != nullptr) {
      RenderSceneNode(*child, range);
    }
  }
  if (!node.children_transform.IsIdentity()) {
    RenderCommand(PopTransformCommand{});
  }
  for (std::size_t index = 0; index < node.child_clips.size(); ++index) {
    RenderCommand(PopClipCommand{});
  }
  ReplayDrawing(node.foreground, range);
  if (needs_save) {
    command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Restore));
  }
}

void WebRenderer::RenderCommand(const DrawRectCommand& command) {
  if (command.rect.IsEmpty()) {
    return;
  }
  EncodeBrush(command.rect, command.brush, false);
  if (command.corner_radii == CornerRadii{}) {
    command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::FillRect));
    command_floats_.insert(command_floats_.end(), {
        command.rect.x, command.rect.y, command.rect.width, command.rect.height,
    });
    return;
  }
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::FillRoundedRect));
  command_floats_.insert(command_floats_.end(), {
      command.rect.x, command.rect.y, command.rect.width, command.rect.height,
      command.corner_radii.top_left, command.corner_radii.top_right,
      command.corner_radii.bottom_right, command.corner_radii.bottom_left,
  });
}

void WebRenderer::RenderCommand(const DrawTextCommand& command, const TextLayoutBackend* prepared) {
  if (command.rect.IsEmpty()) {
    return;
  }
  const auto* resolved = dynamic_cast<const WebTextLayout*>(prepared);
  const auto paragraph = resolved ? nullptr : ParagraphFor(command.text, command.style, command.rect.width,
                                                           command.options, true);
  const WebTextLayout& layout = resolved ? *resolved : *paragraph;
  const float remaining_height = std::max(0.0F, command.rect.height - layout.Metrics().size.height);
  float vertical_offset = 0.0F;
  if (command.options.vertical_align == TextVerticalAlign::Center) {
    vertical_offset = remaining_height * 0.5F;
  } else if (command.options.vertical_align == TextVerticalAlign::Bottom) {
    vertical_offset = remaining_height;
  }
  const std::uint32_t base_font_offset = InternFrameFont(command.style.font);
  const std::uint32_t rtl = layout.Direction() == TextDirection::RightToLeft ? 1U : 0U;
  const std::uint32_t lang_offset = InternFrameString(command.options.shaping.locale);
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::Save),
      static_cast<std::uint32_t>(PaintOp::SetupParagraph),
      base_font_offset,
      rtl,
      lang_offset,
  });
  command_floats_.insert(command_floats_.end(), {
      command.rect.x, command.rect.y, command.rect.width, command.rect.height,
  });
  // Cached geometry ignores paint-only changes, so replay resolves appearance from the current command.
  const auto runs = ResolveTextRuns(command.text, command.style);
  const float origin_x = command.rect.x + command.paragraph_offset.x;
  const float origin_y = command.rect.y + command.paragraph_offset.y + vertical_offset;
  const auto draw_capsule = [&](float left, float right, float ascent, float descent, float baseline_y,
                                const TextSpanBackground& bg) {
    const Rect box{
        left - bg.outset.left,
        baseline_y - ascent - bg.outset.top,
        (right - left) + bg.outset.Horizontal(),
        (ascent + descent) + bg.outset.Vertical(),
    };
    if (box.width <= 0.0F || box.height <= 0.0F) {
      return;
    }
    const float radius = std::clamp(bg.corner_radius, 0.0F, 0.5F * std::min(box.width, box.height));
    if (bg.color.alpha > 0.0F) {
      command_ops_.insert(command_ops_.end(), {
          static_cast<std::uint32_t>(PaintOp::SetSolidFill),
          PackColorRgb(bg.color),
          PackColorAlpha10k(bg.color),
      });
      if (radius > 0.0F) {
        command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::FillRoundedRect));
        command_floats_.insert(command_floats_.end(), {
            box.x, box.y, box.width, box.height, radius, radius, radius, radius,
        });
      } else {
        command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::FillRect));
        command_floats_.insert(command_floats_.end(), {box.x, box.y, box.width, box.height});
      }
    }
    if (bg.border_color.alpha > 0.0F && bg.border_width > 0.0F) {
      const float stroke_w = std::min({bg.border_width, box.width, box.height});
      const float inset = stroke_w * 0.5F;
      const Rect stroke_box{box.x + inset, box.y + inset,
                            std::max(0.0F, box.width - stroke_w), std::max(0.0F, box.height - stroke_w)};
      const float stroke_r =
          std::clamp(radius - inset, 0.0F, 0.5F * std::min(stroke_box.width, stroke_box.height));
      command_ops_.insert(command_ops_.end(), {
          static_cast<std::uint32_t>(PaintOp::StrokeCapsuleOutline),
          PackColorRgb(bg.border_color),
          PackColorAlpha10k(bg.border_color),
      });
      command_floats_.insert(command_floats_.end(), {
          stroke_box.x, stroke_box.y, stroke_box.width, stroke_box.height, stroke_r, stroke_w,
      });
    }
  };
  for (const WebTextLayout::Line& line : layout.Lines()) {
    const float baseline_y = origin_y + line.baseline;
    struct PendingCapsule {
      TextSpanBackground bg{};
      float left = 0.0F;
      float right = 0.0F;
      float ascent = 0.0F;
      float descent = 0.0F;
      bool active = false;
    } pending;
    const auto flush_pending = [&] {
      if (pending.active) {
        draw_capsule(pending.left, pending.right, pending.ascent, pending.descent, baseline_y, pending.bg);
        pending.active = false;
      }
    };
    auto bg_run = std::lower_bound(runs.begin(), runs.end(), line.start, [](const auto& item, TextOffset offset) {
      return item.range.end <= offset;
    });
    for (; bg_run != runs.end() && bg_run->range.start < line.end; ++bg_run) {
      if (!bg_run->background.IsVisible()) {
        flush_pending();
        continue;
      }
      const TextRange range{std::max(line.start, bg_run->range.start), std::min(line.end, bg_run->range.end)};
      const Rect fragment =
          resolved ? layout.FragmentRect(line, range) : layout.PaintFragmentRect(context_, line, range);
      const float frag_left = origin_x + fragment.x;
      const float frag_right = frag_left + fragment.width;
      const FontMetrics metrics = CachedMetrics(bg_run->style.font);
      const float run_ascent = bg_run->inline_object ? bg_run->inline_object->ascent
                                                     : metrics.ascent + metrics.leading * 0.5F;
      const float run_descent = bg_run->inline_object ? bg_run->inline_object->descent
                                                      : metrics.descent + metrics.leading * 0.5F;
      if (pending.active && pending.bg == bg_run->background &&
          (std::abs(frag_left - pending.right) <= 0.5F || std::abs(pending.left - frag_right) <= 0.5F)) {
        pending.left = std::min(pending.left, frag_left);
        pending.right = std::max(pending.right, frag_right);
        pending.ascent = std::max(pending.ascent, run_ascent);
        pending.descent = std::max(pending.descent, run_descent);
      } else {
        flush_pending();
        pending = {bg_run->background, frag_left, frag_right, run_ascent, run_descent, true};
      }
    }
    flush_pending();

    auto run = std::lower_bound(runs.begin(), runs.end(), line.start, [](const auto& item, TextOffset offset) {
      return item.range.end <= offset;
    });
    for (; run != runs.end() && run->range.start < line.end; ++run) {
      if (run->inline_object) {
        continue;
      }
      const TextRange range{std::max(line.start, run->range.start), std::min(line.end, run->range.end)};
      const Rect fragment =
          resolved ? layout.FragmentRect(line, range) : layout.PaintFragmentRect(context_, line, range);
      const float x = origin_x + fragment.x;
      const std::string slice = command.text.TextInRange(range);
      const auto text_offset = static_cast<std::uint32_t>(command_strings_.size());
      command_strings_.insert(command_strings_.end(), slice.begin(), slice.end());
      command_strings_.push_back('\0');
      const std::uint32_t font_offset =
          run->style.font == command.style.font ? base_font_offset : InternFrameFont(run->style.font);
      command_ops_.insert(command_ops_.end(), {
          static_cast<std::uint32_t>(PaintOp::FillParagraphText),
          PackColorRgb(run->style.foreground),
          PackColorAlpha10k(run->style.foreground),
          font_offset,
          text_offset,
      });
      command_floats_.insert(command_floats_.end(), {x, baseline_y});
      if (run->style.decoration != TextDecoration::None) {
        AppendTextDecorationOps(
            command_ops_,
            command_floats_,
            x,
            baseline_y,
            fragment.width,
            run->style,
            CachedMetrics(run->style.font)
        );
      }
    }
  }
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Restore));
}

void WebRenderer::RenderCommand(const DrawTextRunsCommand& command) {
  for (const TextRun& run : command.runs) {
    if (run.text.empty() || run.style.foreground.alpha <= 0.0F) {
      continue;
    }
    const TextDirection direction = ResolveWebTextDirection(run.text, run.shaping.direction);
    const std::uint32_t font_offset = InternFrameFont(run.style.font);
    const std::uint32_t rtl = direction == TextDirection::RightToLeft ? 1U : 0U;
    const std::uint32_t lang_offset = InternFrameString(run.shaping.locale);
    const bool decorated = run.style.decoration != TextDecoration::None;
    float width = 0.0F;
    if (decorated) {
      const std::string css_font = CssFont(run.style.font);
      width = MeasureWebTextWidth(
          context_.as_handle(),
          css_font.c_str(),
          CssDirection(direction),
          run.shaping.locale.empty() ? "inherit" : run.shaping.locale.c_str(),
          run.text.data(),
          run.text.size(),
          1
      );
    }
    const auto text_offset = static_cast<std::uint32_t>(command_strings_.size());
    command_strings_.insert(command_strings_.end(), run.text.begin(), run.text.end());
    command_strings_.push_back('\0');
    command_ops_.insert(command_ops_.end(), {
        static_cast<std::uint32_t>(PaintOp::FillTextRun),
        PackColorRgb(run.style.foreground),
        PackColorAlpha10k(run.style.foreground),
        font_offset,
        rtl,
        lang_offset,
        text_offset,
    });
    command_floats_.insert(command_floats_.end(), {run.baseline_origin.x, run.baseline_origin.y});
    if (decorated) {
      AppendTextDecorationOps(
          command_ops_,
          command_floats_,
          run.baseline_origin.x,
          run.baseline_origin.y,
          width,
          run.style,
          CachedMetrics(run.style.font)
      );
    }
  }
}

void WebRenderer::RenderCommand(const DrawImageCommand& command) {
  const auto identity = RasterImageIdentity(command.image);
  val image = val::take_ownership(GetWebImage(session_id_, identity));
  if (image.isNull() || image.isUndefined()) {
    if (session_id_ == 0) {
      const auto* bitmap = std::get_if<Bitmap>(&command.image);
      if (!bitmap) {
        offscreen_image_unavailable_ = true;
        return;
      }
      image = val::take_ownership(MakeWebBitmapCanvas(bitmap->PixelWidth(), bitmap->PixelHeight(),
                                                    bitmap->Pixels().data()));
    } else if (const auto* bitmap = std::get_if<Bitmap>(&command.image)) {
      const auto bytes = bitmap->Pixels();
      RequestWebImageDecode(session_id_, identity, bytes.data(), bytes.size(), "",
                            bitmap->PixelWidth(), bitmap->PixelHeight());
      image = val::take_ownership(GetWebImage(session_id_, identity));
      if (image.isNull() || image.isUndefined()) return;
    } else {
      const auto& asset = std::get<ImageAsset>(command.image);
      const auto bytes = asset.EncodedBytes();
      const std::string mime_type{asset.MimeType()};
      RequestWebImageDecode(session_id_, identity, bytes.data(), bytes.size(), mime_type.c_str(), 0, 0);
      return;
    }
  }
  FlushCommands();
  context_.call<void>("save");
  context_.set("globalAlpha", context_["globalAlpha"].as<double>() * command.opacity);
  context_.set("imageSmoothingEnabled", command.sampling == ImageSampling::Linear);
  const float scale = RasterImageScale(command.image);
  context_.call<void>(
      "drawImage",
      image,
      command.source.x * scale,
      command.source.y * scale,
      command.source.width * scale,
      command.source.height * scale,
      command.destination.x,
      command.destination.y,
      command.destination.width,
      command.destination.height
  );
  context_.call<void>("restore");
}

void WebRenderer::RenderCommand(const DrawExternalTextureCommand& command) {
  const val* frame = FrameFor(command.texture);
  if (frame == nullptr) {
    return;
  }
  const float frame_width = NumberProperty(*frame, "displayWidth", 0.0F);
  const float frame_height = NumberProperty(*frame, "displayHeight", 0.0F);
  const Size intrinsic_size = command.texture->IntrinsicSize();
  if (frame_width <= 0.0F || frame_height <= 0.0F || intrinsic_size.width <= 0.0F || intrinsic_size.height <= 0.0F) {
    return;
  }
  const float scale_x = frame_width / intrinsic_size.width;
  const float scale_y = frame_height / intrinsic_size.height;
  FlushCommands();
  context_.call<void>("save");
  context_.set("globalAlpha", context_["globalAlpha"].as<double>() * command.opacity);
  context_.set("imageSmoothingEnabled", command.sampling == ImageSampling::Linear);
  context_.call<void>(
      "drawImage",
      *frame,
      command.source.x * scale_x,
      command.source.y * scale_y,
      command.source.width * scale_x,
      command.source.height * scale_y,
      command.destination.x,
      command.destination.y,
      command.destination.width,
      command.destination.height
  );
  context_.call<void>("restore");
}

void WebRenderer::RenderCommand(const DrawCircleCommand& command) {
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::FillCircle),
      PackColorRgb(command.color),
      PackColorAlpha10k(command.color),
  });
  command_floats_.insert(command_floats_.end(), {command.center.x, command.center.y, command.radius});
}

void WebRenderer::RenderCommand(const DrawLineCommand& command) {
  if (command.start == command.end || command.style.width <= 0.0F) {
    return;
  }
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::DrawLine),
      PackColorRgb(command.color),
      PackColorAlpha10k(command.color),
  });
  command_floats_.insert(command_floats_.end(), {
      command.start.x, command.start.y, command.end.x, command.end.y,
  });
  EncodeStrokeStyle(command.style);
}

void WebRenderer::RenderCommand(const DrawArcCommand& command) {
  if (command.radius <= 0.0F || command.style.width <= 0.0F || command.sweep_angle == 0.0F) {
    return;
  }
  std::uint32_t flags = command.sweep_angle < 0.0F ? 1U : 0U;
  if (std::abs(command.sweep_angle) >= 2.0F * std::numbers::pi_v<float> - 0.0001F) {
    flags |= 2U;
  }
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::DrawArc),
      PackColorRgb(command.color),
      PackColorAlpha10k(command.color),
      flags,
  });
  command_floats_.insert(command_floats_.end(), {
      command.center.x,
      command.center.y,
      command.radius,
      command.start_angle,
      command.start_angle + command.sweep_angle,
  });
  EncodeStrokeStyle(command.style);
}

void WebRenderer::RenderCommand(const DrawBorderCommand& command) {
  if (command.style.width <= 0.0F) {
    return;
  }
  if (!command.corner_radii.IsUniform() || !command.style.dash_pattern.empty() ||
      command.style.join != StrokeJoin::Miter || command.style.miter_limit != 4.0F) {
    RenderCommand(StrokePathCommand{
        CreateBorderStrokePath(command.rect, command.corner_radii, command.style.width),
        command.color,
        command.rect,
        command.style,
    });
    return;
  }
  const float inset = command.style.width * 0.5F;
  const Rect rect{
      command.rect.x + inset,
      command.rect.y + inset,
      std::max(0.0F, command.rect.width - command.style.width),
      std::max(0.0F, command.rect.height - command.style.width),
  };
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::StrokeRoundedRect),
      PackColorRgb(command.color),
      PackColorAlpha10k(command.color),
  });
  command_floats_.insert(command_floats_.end(), {
      rect.x,
      rect.y,
      rect.width,
      rect.height,
      std::max(0.0F, command.corner_radii.top_left - inset),
  });
  EncodeStrokeStyle(command.style);
}

void WebRenderer::RenderCommand(const DrawShadowCommand& command) {
  const ResolvedShadow resolved = ResolveShadow(command);
  if (resolved.IsEmpty() || command.color.alpha <= 0.0F) {
    return;
  }
  FlushCommands();
  val caster = val::global("Path2D").new_();
  val excluded_path = val::global("Path2D").new_();
  AddRoundedRect(caster, resolved.caster, resolved.corner_radii);
  AddRoundedRect(excluded_path, command.rect, command.corner_radii);
  const Rect bounds = resolved.bounds;
  DrawExteriorShadow(context_.as_handle(), caster.as_handle(), excluded_path.as_handle(), val::undefined().as_handle(),
                     CssColor(command.color).c_str(), resolved.standard_deviation * 2.0F, 0, 0,
                     bounds.x, bounds.y, bounds.width, bounds.height);
}

void WebRenderer::RenderBackdrop(const DrawBackdropCommand& command, CommandRange& range) {
  if (range.batch_index >= range.batches.size()) return;
  const auto& batch = range.batches[range.batch_index];
  if (batch[range.draw_index].command_index != range.cursor - 1) return;
  if (backdrop_.isUndefined()) {
    backdrop_ = val::take_ownership(CreateWebBackdrop());
  }
  if (!backdrop_.isNull()) {
    FlushCommands();
    if (range.draw_index == 0) {
      const auto& filter = command.filter;
      std::string_view source;
      bool es300 = false;
      if (const auto* shader = BackdropAccess::Shader(filter)) {
        source = BackdropAccess::Source(*shader, BackdropShader::Language::GlslEs300);
        es300 = !source.empty();
        if (!es300) source = BackdropAccess::Source(*shader, BackdropShader::Language::GlslEs100);
      }
      const auto count = BackdropAccess::Parameters(filter).size();
      std::vector<float> data;
      // The JavaScript capture reads 22 geometry floats per draw, followed by that draw's shader parameters.
      data.reserve(batch.size() * (22 + count));
      for (const auto& draw : batch) {
        const auto& effect = *draw.command;
        const auto& rect = effect.rect;
        const auto& radii = effect.corner_radii;
        const auto sample = BackdropAccess::SampleBounds(effect);
        const auto& outsets = BackdropAccess::Sampling(effect.filter).outsets;
        const auto& t = draw.transform;
        data.insert(data.end(), {
            rect.x, rect.y, rect.width, rect.height,
            radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left,
            sample.x, sample.y, sample.width, sample.height,
            outsets.top, outsets.right, outsets.bottom, outsets.left,
            t.m11, t.m12, t.m21, t.m22, t.translate_x, t.translate_y,
        });
        const auto parameters = BackdropAccess::Parameters(effect.filter);
        data.insert(data.end(), parameters.begin(), parameters.end());
      }
      backdrop_.call<void>("capture", context_, std::string(source), es300,
          val(emscripten::typed_memory_view(data.size(), data.data())), count,
          BackdropAccess::Sampling(filter).blur_sigma);
    }
    const auto& rect = command.rect;
    const auto& radii = command.corner_radii;
    const float rect_values[]{rect.x, rect.y, rect.width, rect.height};
    const float radius_values[]{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
    backdrop_.call<void>("draw", context_, val(emscripten::typed_memory_view(4, rect_values)),
                         val(emscripten::typed_memory_view(4, radius_values)));
  }
  if (++range.draw_index == batch.size()) {
    range.draw_index = 0;
    ++range.batch_index;
  }
}

void WebRenderer::RenderCommand(const FillPathCommand& command) {
  if (command.path.IsEmpty()) {
    return;
  }
  EncodeBrush(command.brush_bounds, command.brush, false);
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::FillPath),
      command.fill_rule == PathFillRule::EvenOdd ? 1U : 0U,
  });
  EncodePath(command.path);
}

void WebRenderer::RenderCommand(const StrokePathCommand& command) {
  if (command.path.IsEmpty() || command.style.width <= 0.0F) {
    return;
  }
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Save));
  EncodeBrush(command.brush_bounds, command.brush, true);
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::StrokePath));
  EncodeStrokeStyle(command.style);
  EncodePath(command.path);
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Restore));
}

void WebRenderer::RenderCommand(const DrawPathShadowCommand& command) {
  if (command.color.alpha <= 0.0F || command.path.IsEmpty()) {
    return;
  }
  FlushCommands();
  val caster = val::global("Path2D").new_();
  AddPath(caster, command.path);
  val excluded_path = caster;
  if (command.excluded_path) {
    excluded_path = val::global("Path2D").new_();
    AddPath(excluded_path, *command.excluded_path);
  }
  const bool winding = command.fill_rule == PathFillRule::NonZero;
  if (winding && shadow_canvas_.isUndefined()) {
    shadow_canvas_ = val::global("document").call<val>("createElement", std::string("canvas"));
  }
  const Rect bounds = ShadowBounds(command);
  DrawExteriorShadow(context_.as_handle(), caster.as_handle(), excluded_path.as_handle(),
                     winding ? shadow_canvas_.as_handle() : val::undefined().as_handle(),
                     CssColor(command.color).c_str(), command.blur_radius * 2.0F / 3.0F, command.offset.x,
                     command.offset.y, bounds.x, bounds.y, bounds.width, bounds.height);
}

void WebRenderer::RenderCommand(const PushClipCommand& command) {
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Save));
  if (command.corner_radii == CornerRadii{}) {
    command_ops_.insert(command_ops_.end(), {static_cast<std::uint32_t>(PaintOp::ClipRects), 1U});
    command_floats_.insert(command_floats_.end(), {
        command.rect.x, command.rect.y, command.rect.width, command.rect.height,
    });
    return;
  }
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::ClipRoundedRect));
  command_floats_.insert(command_floats_.end(), {
      command.rect.x, command.rect.y, command.rect.width, command.rect.height,
      command.corner_radii.top_left, command.corner_radii.top_right,
      command.corner_radii.bottom_right, command.corner_radii.bottom_left,
  });
}

void WebRenderer::RenderCommand(const PushPathClipCommand& command) {
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::Save),
      static_cast<std::uint32_t>(PaintOp::ClipPath),
      command.fill_rule == PathFillRule::EvenOdd ? 1U : 0U,
  });
  EncodePath(command.path);
}

void WebRenderer::RenderCommand(const PopClipCommand&) {
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Restore));
}

void WebRenderer::RenderCommand(const PushTransformCommand& command) {
  command_ops_.insert(command_ops_.end(), {
      static_cast<std::uint32_t>(PaintOp::Save),
      static_cast<std::uint32_t>(PaintOp::Transform),
  });
  command_floats_.insert(command_floats_.end(), {
      command.transform.m11, command.transform.m12,
      command.transform.m21, command.transform.m22,
      command.transform.translate_x, command.transform.translate_y,
  });
}

void WebRenderer::RenderCommand(const PopTransformCommand&) {
  command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Restore));
}

void WebRenderer::RenderCommand(const PlacePlatformViewCommand&) {
  throw std::logic_error("HuxerUI Web renderer received a PlatformView outside RenderComposition");
}

void WebRenderer::Draw(const RenderFrame& frame) {
  DrawTarget(canvas_, frame, nullptr, true, TakeInvalidation());
}

Bitmap WebRenderer::Rasterize(const RenderFrame& frame, Rect bounds, float scale) {
  const Size pixels = BitmapDimensions(bounds, scale);
  const auto width = static_cast<unsigned int>(pixels.width);
  const auto height = static_cast<unsigned int>(pixels.height);
  viewport_ = {bounds.width, bounds.height};
  display_scale_ = scale;
  pixel_width_ = width;
  pixel_height_ = height;
  scale_x_ = static_cast<double>(scale);
  scale_y_ = static_cast<double>(scale);
  has_viewport_size_ = false;
  canvas_.set("width", width);
  canvas_.set("height", height);
  offscreen_image_unavailable_ = false;
  BeginFrame();
  DrawTarget(canvas_, frame, nullptr, false, true);
  return offscreen_image_unavailable_ ? Bitmap{} : ReadCanvas();
}

Bitmap WebRenderer::ReadCanvas() const {
  const auto width = canvas_["width"].as<unsigned int>();
  const auto height = canvas_["height"].as<unsigned int>();
  if (!width || !height) return {};
  Bytes bytes(BitmapByteSize(width, height));
  if (!ReadWebCanvas(canvas_.as_handle(), width, height, bytes.data())) return {};
  return Bitmap::FromRgba8(width, height, std::move(bytes), display_scale_);
}

void WebRenderer::DrawSlice(
    const val& canvas,
    const RenderFrame& frame,
    std::size_t first_command,
    std::size_t command_count,
    bool draw_background,
    bool force_redraw
) {
  const std::size_t end = command_count > std::numeric_limits<std::size_t>::max() - first_command
                              ? std::numeric_limits<std::size_t>::max()
                              : first_command + command_count;
  CommandRange range{first_command, end, 0};
  DrawTarget(canvas, frame, &range, draw_background, force_redraw);
}

void WebRenderer::DrawTarget(
    const val& canvas, const RenderFrame& frame, CommandRange* range, bool draw_background, bool force_redraw
) {
  val previous_context = context_;
  context_ = canvas.strictlyEquals(canvas_) ? base_context_ : canvas.call<val>("getContext", std::string("2d"));
  if (context_.isNull() || context_.isUndefined()) {
    context_ = std::move(previous_context);
    throw std::runtime_error("HuxerUI Web Canvas 2D context is unavailable");
  }

  if (has_viewport_size_) {
    const val current_width = canvas["width"];
    const val current_height = canvas["height"];
    const bool width_matches =
        !current_width.isUndefined() && !current_width.isNull() && current_width.as<unsigned int>() == pixel_width_;
    const bool height_matches =
        !current_height.isUndefined() && !current_height.isNull() && current_height.as<unsigned int>() == pixel_height_;
    if (!width_matches || !height_matches) {
      val target_canvas = canvas;
      target_canvas.set("width", pixel_width_);
      target_canvas.set("height", pixel_height_);
      force_redraw = true;
    }
    if (pixel_width_ == 0 || pixel_height_ == 0) {
      context_ = std::move(previous_context);
      return;
    }
  }

  if (!force_redraw && !frame.damage.full && frame.damage.rects.empty()) {
    context_ = std::move(previous_context);
    return;
  }
  const float min_scale = static_cast<float>(std::max(1e-4, std::min(scale_x_, scale_y_)));
  // Pixels outside a dirty region still include last frame's foreground and cannot serve as the backdrop unless the
  // dirty region is expanded across every overlapping backdrop batch's sample bounds.
  CommandRange whole{0, std::numeric_limits<std::size_t>::max(), 0};
  if (RenderSceneHasBackdrop(frame.scene.root)) {
    if (range == nullptr) {
      range = &whole;
    }
    range->batches = PlanBackdropBatches(*frame.scene.root, range->first, range->end - range->first, 1.0F / min_scale);
  }
  const Rect viewport_bounds{0.0F, 0.0F, viewport_.width, viewport_.height};
  const bool full_redraw = force_redraw || frame.damage.full;
  std::vector<Rect> regions = frame.damage.rects;
  if (full_redraw) {
    regions = {viewport_bounds};
  } else if (range != nullptr && !range->batches.empty()) {
    std::optional<Rect> damage_union;
    for (const Rect& rect : frame.damage.rects) {
      const Rect clamped = rect.Intersection(viewport_bounds);
      if (!clamped.IsEmpty()) {
        if (!damage_union.has_value()) {
          damage_union = clamped;
        } else {
          const float left = std::min(damage_union->x, clamped.x);
          const float top = std::min(damage_union->y, clamped.y);
          const float right = std::max(damage_union->x + damage_union->width, clamped.x + clamped.width);
          const float bottom = std::max(damage_union->y + damage_union->height, clamped.y + clamped.height);
          damage_union = Rect{left, top, right - left, bottom - top};
        }
      }
    }
    if (!damage_union.has_value()) {
      range->batches.clear();
    } else if (const auto repaint =
                   PlanBackdropRepaint(range->batches, *damage_union, viewport_bounds, min_scale)) {
      regions = {*repaint};
    }
  }
  std::erase_if(regions, [](const Rect& region) { return region.IsEmpty(); });
  if (regions.empty()) {
    context_ = std::move(previous_context);
    return;
  }

  const std::uint64_t initial_flushes = command_flush_count_;
  try {
    ResetCommandBuffer();
    command_ops_.insert(command_ops_.end(), {
        static_cast<std::uint32_t>(PaintOp::Save),
        static_cast<std::uint32_t>(PaintOp::SetIdentityTransform),
    });
    for (const Rect& region : regions) {
      if (!draw_background) {
        const float left = static_cast<float>(std::floor(static_cast<double>(region.x) * scale_x_));
        const float top = static_cast<float>(std::floor(static_cast<double>(region.y) * scale_y_));
        const float right = static_cast<float>(std::ceil(static_cast<double>(region.x + region.width) * scale_x_));
        const float bottom = static_cast<float>(std::ceil(static_cast<double>(region.y + region.height) * scale_y_));
        command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::ClearRect));
        command_floats_.insert(command_floats_.end(), {left, top, right - left, bottom - top});
      }
    }
    command_ops_.insert(command_ops_.end(), {
        static_cast<std::uint32_t>(PaintOp::ClipRects),
        static_cast<std::uint32_t>(regions.size()),
    });
    for (const Rect& region : regions) {
      const float left = static_cast<float>(std::floor(static_cast<double>(region.x) * scale_x_));
      const float top = static_cast<float>(std::floor(static_cast<double>(region.y) * scale_y_));
      const float right = static_cast<float>(std::ceil(static_cast<double>(region.x + region.width) * scale_x_));
      const float bottom = static_cast<float>(std::ceil(static_cast<double>(region.y + region.height) * scale_y_));
      command_floats_.insert(command_floats_.end(), {left, top, right - left, bottom - top});
    }
    if (draw_background) {
      const float fill_width = static_cast<float>(
          pixel_width_ > 0 ? static_cast<double>(pixel_width_)
                           : std::ceil(static_cast<double>(viewport_.width) * scale_x_));
      const float fill_height = static_cast<float>(
          pixel_height_ > 0 ? static_cast<double>(pixel_height_)
                            : std::ceil(static_cast<double>(viewport_.height) * scale_y_));
      constexpr Color background = Color::Rgb(247, 248, 250);
      command_ops_.insert(command_ops_.end(), {
          static_cast<std::uint32_t>(PaintOp::SetSolidFill),
          PackColorRgb(background),
          PackColorAlpha10k(background),
          static_cast<std::uint32_t>(PaintOp::FillRect),
      });
      command_floats_.insert(command_floats_.end(), {0.0F, 0.0F, fill_width, fill_height});
    }
    command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::SetViewportTransform));
    if (frame.scene.root != nullptr) {
      RenderSceneNode(*frame.scene.root, range);
    }
    command_ops_.push_back(static_cast<std::uint32_t>(PaintOp::Restore));
    FlushCommands();
  } catch (...) {
    ResetCommandBuffer();
    if (command_flush_count_ != initial_flushes) {
      try {
        context_.call<void>("restore");
      } catch (...) {
      }
    }
    context_ = std::move(previous_context);
    throw;
  }
  context_ = std::move(previous_context);
}

namespace {

using BitmapCodecCompletion = std::function<void(const val&)>;

template <class T, class Start, class Read>
Task<T> WebBitmapCodec(Start start, Read read) {
  return AwaitCallback<T>([start = std::move(start), read = std::move(read)](CallbackCompletion<T> complete) {
    auto operation = val::object();
    auto callback = std::make_unique<BitmapCodecCompletion>([complete, read](const val& result) {
      try {
        if (result.isNull()) throw std::runtime_error("HuxerUI browser image codec failed");
        complete.Complete(read(result));
      } catch (...) {
        complete.Fail(std::current_exception());
      }
    });
    auto* registered = callback.get();
    std::function<void()> cancel = [operation, registered] {
      CancelWebBitmapCodec(operation.as_handle());
      delete registered;
    };
    start(operation.as_handle(), reinterpret_cast<std::uintptr_t>(callback.release()));
    return cancel;
  });
}

Bytes CopyWebPixels(const val& source) {
  Bytes bytes(source["length"].as<std::size_t>());
  val(emscripten::typed_memory_view(bytes.size(), reinterpret_cast<unsigned char*>(bytes.data())))
      .call<void>("set", source);
  return bytes;
}

} // namespace

extern "C" EMSCRIPTEN_KEEPALIVE void huxerui_web_bitmap_complete(std::uintptr_t handle, emscripten::EM_VAL result) {
  const std::unique_ptr<BitmapCodecCompletion> callback(reinterpret_cast<BitmapCodecCompletion*>(handle));
  (*callback)(val::take_ownership(result));
}

Task<Bitmap> DecodeBitmap(ImageAsset image, std::uint16_t) {
  if (!image.HasValue()) throw std::logic_error("HuxerUI cannot decode a missing image asset");
  const auto scale = image.Scale();
  co_return co_await WebBitmapCodec<Bitmap>([image](emscripten::EM_VAL handle, std::uintptr_t callback) {
    const auto bytes = image.EncodedBytes();
    const std::string mime(image.MimeType());
    StartWebBitmapCodec(handle, callback, bytes.data(), bytes.size(), mime.c_str(), 0, 0, 0.0);
  }, [scale](const val& result) {
    return Bitmap::FromRgba8(result["width"].as<std::uint32_t>(), result["height"].as<std::uint32_t>(),
                             CopyWebPixels(result["bytes"]), scale);
  });
}

Task<Bytes> EncodeBitmap(Bitmap bitmap, ImageEncodeOptions options) {
  const bool jpeg = options.format == ImageFormat::Jpeg;
  if (jpeg) bitmap = FlattenBitmap(std::move(bitmap), options.jpeg_background);
  co_return co_await WebBitmapCodec<Bytes>([bitmap, options, jpeg](emscripten::EM_VAL handle, std::uintptr_t callback) {
    const auto bytes = bitmap.Pixels();
    StartWebBitmapCodec(handle, callback, bytes.data(), bytes.size(), jpeg ? "image/jpeg" : "image/png",
                        bitmap.PixelWidth(), bitmap.PixelHeight(), options.jpeg_quality / 100.0);
  }, [](const val& result) { return CopyWebPixels(result["bytes"]); });
}

std::unique_ptr<OffscreenRenderer> OffscreenRenderer::Create() {
  auto canvas = emscripten::val::global("document").call<emscripten::val>("createElement", std::string("canvas"));
  return std::make_unique<OffscreenRendererImpl<WebRenderer>>(0, std::move(canvas));
}

} // namespace huxerui::detail
