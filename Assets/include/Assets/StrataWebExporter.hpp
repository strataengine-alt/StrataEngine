#pragma once

#include "Assets/SceneCodec.hpp"
#include "Core/ECS.hpp"
#include "Core/PathResolver.hpp"
#include <filesystem>
#include <fstream>
#include <string>

namespace StrataEngine::Assets {

struct WebExportResult {
    bool        success = false;
    std::string outputDir;
    std::string message;
};

class StrataWebExporter {
public:
    static WebExportResult ExportSceneToWebGPU(
        entt::registry* registry,
        const std::string& outputDirStr,
        const std::string& gameTitle = "StrataEngine WebGPU")
    {
        WebExportResult res{};
        if (!registry) {
            res.message = "Registry is null.";
            return res;
        }

        namespace fs = std::filesystem;
        fs::path outDir(outputDirStr);
        std::error_code ec;
        fs::create_directories(outDir / "assets", ec);
        if (ec) {
            res.message = "Failed to create output directory: " + outDir.string();
            return res;
        }

        // 1. Export scene JSON
        nlohmann::json sceneJson = Assets::SceneCodec::SerializeRegistryToJson(registry, false);
        {
            std::ofstream f(outDir / "scene.strata.json");
            if (!f.is_open()) {
                res.message = "Failed to write scene.strata.json";
                return res;
            }
            f << sceneJson.dump(2);
        }

        // 2. Copy referenced textures & sprites into assets/
        auto copyIfExists = [&](const std::string& relOrAbs) {
            if (relOrAbs.empty() || relOrAbs.rfind("procedural://", 0) == 0) return;
            fs::path src = Core::PathResolver::Resolve(relOrAbs);
            if (!fs::exists(src)) src = fs::path(relOrAbs);
            if (fs::exists(src) && fs::is_regular_file(src)) {
                fs::copy_file(src, outDir / "assets" / src.filename(), fs::copy_options::overwrite_existing, ec);
            }
        };
        for (auto [e, mat] : registry->view<MaterialComponent>().each()) {
            copyIfExists(mat.albedoMapPath);
            copyIfExists(mat.normalMapPath);
        }
        for (auto [e, sp] : registry->view<Sprite2DComponent>().each()) {
            copyIfExists(sp.texturePath);
            copyIfExists(sp.flipbookPath);
        }

        // 3. Write index.html (with HP bar, Enemy Counter, Game Over / Restart overlay)
        {
            std::ofstream f(outDir / "index.html");
            f << R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8" />
<meta name="viewport" content="width=device-width, initial-scale=1.0" />
<title>)HTML" << gameTitle << R"HTML(</title>
<style>
  * { box-sizing: border-box; margin: 0; padding: 0; }
  html, body { width: 100%; height: 100%; overflow: hidden; background: #0e1117; font-family: system-ui, sans-serif; color: #eef2f8; }
  canvas { width: 100vw; height: 100vh; display: block; }
  #hud { position: fixed; top: 14px; left: 16px; background: rgba(14,18,26,0.82); padding: 10px 14px; border-radius: 8px; border: 1px solid rgba(110,165,255,0.30); font-size: 13px; line-height: 1.5; pointer-events: none; min-width: 260px; }
  #hpWrap { width: 100%; height: 10px; background: #262c38; border-radius: 5px; overflow: hidden; margin: 6px 0; }
  #hpBar { width: 100%; height: 100%; background: linear-gradient(90deg,#2ecc71,#52e58e); transition: width 0.12s; }
  #overlay { position: fixed; inset: 0; display: none; align-items: center; justify-content: center; background: rgba(10,12,18,0.82); flex-direction: column; gap: 14px; }
  #overlay button { padding: 10px 22px; border: 0; border-radius: 6px; background: #3b82f6; color: #fff; font-weight: 600; cursor: pointer; font-size: 15px; }
  #err { position: fixed; inset: 0; display: none; align-items: center; justify-content: center; background: rgba(10,12,18,0.94); padding: 24px; text-align: center; }
</style>
</head>
<body>
<canvas id="strataCanvas"></canvas>
<div id="hud">
  <div><strong>)HTML" << gameTitle << R"HTML(</strong> &mdash; WebGPU v2</div>
  <div id="hpWrap"><div id="hpBar"></div></div>
  <div id="gameStats">HP: 100 | Enemies: 0</div>
  <div style="opacity:0.78;font-size:12px">WASD/L-Stick: Move &bull; Space/A: Jump &bull; Click/F/X: Attack &bull; Drag/R-Stick: Look</div>
  <div id="stats" style="opacity:0.72;font-size:12px">Initializing WebGPU...</div>
</div>
<div id="overlay">
  <h1 id="ovTitle">Game Over</h1>
  <button id="restartBtn">Restart</button>
</div>
<div id="err"><div><h2>WebGPU Not Available</h2><p id="errMsg" style="margin-top:8px;opacity:0.85"></p></div></div>
<script type="module" src="strata_webgpu.js"></script>
</body>
</html>
)HTML";
        }

        // 4. Write strata_webgpu.js (WebGPU v2: GPUTexture + Pixel-Perfect Sprites + Terrain + Enemy AI + Web Audio)
        {
            std::ofstream f(outDir / "strata_webgpu.js");
            WriteWebGpuRuntimeJS(f);
        }

        // 5. Write run_web_server.bat for one-click local testing
        {
            std::ofstream f(outDir / "run_web_server.bat");
            f << "@echo off\r\n"
              << "echo Starting StrataEngine WebGPU v2 local server at http://localhost:8080 ...\r\n"
              << "start http://localhost:8080\r\n"
              << "python -m http.server 8080\r\n";
        }

        res.success   = true;
        res.outputDir = outDir.string();
        res.message   = "WebGPU v2 build exported to: " + outDir.string();
        return res;
    }

private:
    static void WriteWebGpuRuntimeJS(std::ofstream& f) {
        f << R"JS(
// StrataEngine WebGPU v2 Runtime (WGSL PBR + Textures + Pixel-Perfect HD-2D Sprites + Procedural Terrain + Enemy AI + Web Audio + Gamepad)
const canvas = document.getElementById('strataCanvas');
const statsEl = document.getElementById('stats');
const gameStatsEl = document.getElementById('gameStats');
const hpBarEl = document.getElementById('hpBar');
const overlayEl = document.getElementById('overlay');
const ovTitleEl = document.getElementById('ovTitle');
const restartBtn = document.getElementById('restartBtn');
const errBox = document.getElementById('err');
const errMsg = document.getElementById('errMsg');

function showError(msg) { errMsg.textContent = msg; errBox.style.display = 'flex'; }

// --- Lightweight Web Audio API Synthesizer (Jump / Attack / Hit / Victory) ---
let audioCtx = null;
function playSfx(type) {
  try {
    if (!audioCtx) audioCtx = new (window.AudioContext || window.webkitAudioContext)();
    if (audioCtx.state === 'suspended') audioCtx.resume();
    const osc = audioCtx.createOscillator(), gain = audioCtx.createGain();
    const t = audioCtx.currentTime;
    osc.connect(gain); gain.connect(audioCtx.destination);
    if (type === 'jump') {
      osc.type = 'triangle'; osc.frequency.setValueAtTime(220, t); osc.frequency.exponentialRampToValueAtTime(520, t + 0.14);
      gain.gain.setValueAtTime(0.14, t); gain.gain.exponentialRampToValueAtTime(0.001, t + 0.16);
      osc.start(t); osc.stop(t + 0.16);
    } else if (type === 'attack') {
      osc.type = 'sawtooth'; osc.frequency.setValueAtTime(340, t); osc.frequency.exponentialRampToValueAtTime(110, t + 0.11);
      gain.gain.setValueAtTime(0.14, t); gain.gain.exponentialRampToValueAtTime(0.001, t + 0.12);
      osc.start(t); osc.stop(t + 0.12);
    } else if (type === 'hit') {
      osc.type = 'square'; osc.frequency.setValueAtTime(140, t); osc.frequency.exponentialRampToValueAtTime(55, t + 0.15);
      gain.gain.setValueAtTime(0.16, t); gain.gain.exponentialRampToValueAtTime(0.001, t + 0.16);
      osc.start(t); osc.stop(t + 0.16);
    } else {
      osc.type = 'sine'; osc.frequency.setValueAtTime(440, t); osc.frequency.exponentialRampToValueAtTime(880, t + 0.25);
      gain.gain.setValueAtTime(0.12, t); gain.gain.exponentialRampToValueAtTime(0.001, t + 0.28);
      osc.start(t); osc.stop(t + 0.28);
    }
  } catch {}
}

function mat4Mul(a, b) {
  const o = new Float32Array(16);
  for (let c = 0; c < 4; c++)
    for (let r = 0; r < 4; r++)
      o[c*4+r] = a[0*4+r]*b[c*4+0] + a[1*4+r]*b[c*4+1] + a[2*4+r]*b[c*4+2] + a[3*4+r]*b[c*4+3];
  return o;
}
function mat4Perspective(fovRad, aspect, near, far) {
  const f = 1.0 / Math.tan(fovRad * 0.5), nf = 1.0 / (near - far);
  return new Float32Array([f/aspect,0,0,0, 0,f,0,0, 0,0,far*nf,-1, 0,0,near*far*nf,0]);
}
function mat4LookAt(eye, target, up) {
  let zx = eye[0]-target[0], zy = eye[1]-target[1], zz = eye[2]-target[2];
  let zl = Math.hypot(zx, zy, zz) || 1; zx/=zl; zy/=zl; zz/=zl;
  let xx = up[1]*zz - up[2]*zy, xy = up[2]*zx - up[0]*zz, xz = up[0]*zy - up[1]*zx;
  let xl = Math.hypot(xx, xy, xz) || 1; xx/=xl; xy/=xl; xz/=xl;
  let yx = zy*xz - zz*xy, yy = zz*xx - zx*xz, yz = zx*xy - zy*xx;
  return new Float32Array([
    xx, yx, zx, 0,  xy, yy, zy, 0,  xz, yz, zz, 0,
    -(xx*eye[0]+xy*eye[1]+xz*eye[2]), -(yx*eye[0]+yy*eye[1]+yz*eye[2]), -(zx*eye[0]+zy*eye[1]+zz*eye[2]), 1
  ]);
}
function mat4TRS(pos, rot, scl) {
  const cx = Math.cos(rot[0]), sx = Math.sin(rot[0]);
  const cy = Math.cos(rot[1]), sy = Math.sin(rot[1]);
  const cz = Math.cos(rot[2]), sz = Math.sin(rot[2]);
  const m = new Float32Array(16);
  m[0] = (cy*cz)*scl[0];            m[1] = (cy*sz)*scl[0];            m[2] = (-sy)*scl[0];    m[3] = 0;
  m[4] = (sx*sy*cz - cx*sz)*scl[1]; m[5] = (sx*sy*sz + cx*cz)*scl[1]; m[6] = (sx*cy)*scl[1];  m[7] = 0;
  m[8] = (cx*sy*cz + sx*sz)*scl[2]; m[9] = (cx*sy*sz - sx*cz)*scl[2]; m[10] = (cx*cy)*scl[2]; m[11] = 0;
  m[12] = pos[0]; m[13] = pos[1]; m[14] = pos[2]; m[15] = 1;
  return m;
}

// --- Procedural Terrain FBM (exact parity with ProceduralTerrainAndPCG.hpp) ---
function hashU32(x) { x = Math.imul(x ^ (x >>> 16), 0x7feb352d) >>> 0; x = Math.imul(x ^ (x >>> 15), 0x846ca68b) >>> 0; return (x ^ (x >>> 16)) >>> 0; }
function hash2D(ix, iz, seed) { return (hashU32((Math.imul(ix, 374761393) + Math.imul(iz, 668265263) + Math.imul(seed, 1442695041)) >>> 0) & 0x00ffffff) / 0x01000000; }
function valueNoise2D(x, z, seed) {
  const x0 = Math.floor(x), z0 = Math.floor(z), fx = x - x0, fz = z - z0;
  const u = fx*fx*(3 - 2*fx), v = fz*fz*(3 - 2*fz);
  const n00 = hash2D(x0, z0, seed), n10 = hash2D(x0+1, z0, seed);
  const n01 = hash2D(x0, z0+1, seed), n11 = hash2D(x0+1, z0+1, seed);
  return (n00 + (n10 - n00)*u) + ((n01 + (n11 - n01)*u) - (n00 + (n10 - n00)*u))*v;
}
function sampleTerrainHeight(wx, wz, cfg) {
  let amp = 1.0, freq = cfg.freq, sum = 0.0, norm = 0.0;
  for (let oct = 0; oct < 4; oct++) { sum += valueNoise2D(wx*freq, wz*freq, (cfg.seed + oct*97) >>> 0) * amp; norm += amp; amp *= 0.5; freq *= 2.05; }
  return ((norm > 1e-5 ? sum / norm : 0) - 0.35) * cfg.height;
}

// Vertex layout: pos(3), norm(3), uv(2) => 32 bytes stride
function buildCubeMesh() {
  const V = [
    -0.5,-0.5, 0.5, 0,0,1, 0,1,   0.5,-0.5, 0.5, 0,0,1, 1,1,   0.5, 0.5, 0.5, 0,0,1, 1,0,  -0.5, 0.5, 0.5, 0,0,1, 0,0,
     0.5,-0.5,-0.5, 0,0,-1,0,1,  -0.5,-0.5,-0.5, 0,0,-1,1,1,  -0.5, 0.5,-0.5, 0,0,-1,1,0,   0.5, 0.5,-0.5, 0,0,-1,0,0,
    -0.5, 0.5, 0.5, 0,1,0, 0,1,   0.5, 0.5, 0.5, 0,1,0, 1,1,   0.5, 0.5,-0.5, 0,1,0, 1,0,  -0.5, 0.5,-0.5, 0,1,0, 0,0,
    -0.5,-0.5,-0.5, 0,-1,0,0,1,   0.5,-0.5,-0.5, 0,-1,0,1,1,   0.5,-0.5, 0.5, 0,-1,0,1,0,  -0.5,-0.5, 0.5, 0,-1,0,0,0,
     0.5,-0.5, 0.5, 1,0,0, 0,1,   0.5,-0.5,-0.5, 1,0,0, 1,1,   0.5, 0.5,-0.5, 1,0,0, 1,0,   0.5, 0.5, 0.5, 1,0,0, 0,0,
    -0.5,-0.5,-0.5,-1,0,0, 0,1,  -0.5,-0.5, 0.5,-1,0,0, 1,1,  -0.5, 0.5, 0.5,-1,0,0, 1,0,  -0.5, 0.5,-0.5,-1,0,0, 0,0
  ];
  const I = [];
  for (let f = 0; f < 6; f++) { const b = f*4; I.push(b,b+1,b+2, b,b+2,b+3); }
  return { vertices: new Float32Array(V), indices: new Uint32Array(I) };
}

function buildQuadMesh() {
  const V = [
    -0.5, 0.0, 0.0, 0,0,1, 0,1,
     0.5, 0.0, 0.0, 0,0,1, 1,1,
     0.5, 1.0, 0.0, 0,0,1, 1,0,
    -0.5, 1.0, 0.0, 0,0,1, 0,0
  ];
  return { vertices: new Float32Array(V), indices: new Uint32Array([0,1,2, 0,2,3]) };
}

function buildTerrainMesh(cfg) {
  const res = Math.max(8, Math.min(96, cfg.res));
  const half = cfg.size * 0.5, step = cfg.size / (res - 1);
  const verts = new Float32Array(res * res * 8);
  let k = 0;
  for (let z = 0; z < res; z++) {
    for (let x = 0; x < res; x++) {
      const wx = -half + x * step, wz = -half + z * step;
      const wy = sampleTerrainHeight(wx, wz, cfg);
      const hL = sampleTerrainHeight(wx - 0.25, wz, cfg), hR = sampleTerrainHeight(wx + 0.25, wz, cfg);
      const hD = sampleTerrainHeight(wx, wz - 0.25, cfg), hU = sampleTerrainHeight(wx, wz + 0.25, cfg);
      const nx = hL - hR, ny = 0.5, nz = hD - hU, nl = Math.hypot(nx, ny, nz) || 1;
      verts[k++] = wx; verts[k++] = wy; verts[k++] = wz;
      verts[k++] = nx/nl; verts[k++] = ny/nl; verts[k++] = nz/nl;
      verts[k++] = (wx + half) / 4.0; verts[k++] = (wz + half) / 4.0;
    }
  }
  const idx = new Uint32Array((res - 1) * (res - 1) * 6);
  let p = 0;
  for (let z = 0; z < res - 1; z++) {
    for (let x = 0; x < res - 1; x++) {
      const i00 = z*res + x, i10 = i00 + 1, i01 = i00 + res, i11 = i01 + 1;
      idx[p++] = i00; idx[p++] = i01; idx[p++] = i10;
      idx[p++] = i10; idx[p++] = i01; idx[p++] = i11;
    }
  }
  return { vertices: verts, indices: idx };
}

const WGSL_SHADER = `)JS";
        f << R"JS(
struct Uniforms {
  mvp      : mat4x4<f32>,
  model    : mat4x4<f32>,
  albedo   : vec4<f32>,
  lightDir : vec4<f32>,
  uvRect   : vec4<f32>, // xy = offset, zw = scale
  params   : vec4<f32>, // x = hasTex, y = alphaCutoff, z = isSprite, w = unused
};
@group(0) @binding(0) var<uniform> u : Uniforms;
@group(0) @binding(1) var texSamp : sampler;
@group(0) @binding(2) var texAlbedo : texture_2d<f32>;

struct VSOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) normalW   : vec3<f32>,
  @location(1) uv        : vec2<f32>,
};

@vertex fn vs_main(@location(0) pos : vec3<f32>, @location(1) norm : vec3<f32>, @location(2) uv : vec2<f32>) -> VSOut {
  var o : VSOut;
  o.pos = u.mvp * vec4<f32>(pos, 1.0);
  o.normalW = normalize((u.model * vec4<f32>(norm, 0.0)).xyz);
  o.uv = u.uvRect.xy + uv * u.uvRect.zw;
  return o;
}

fn aces(x : vec3<f32>) -> vec3<f32> {
  return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), vec3<f32>(0.0), vec3<f32>(1.0));
}

@fragment fn fs_main(i : VSOut) -> @location(0) vec4<f32> {
  var baseCol = u.albedo.rgb;
  if (u.params.x > 0.5) {
    let ts = textureSample(texAlbedo, texSamp, i.uv);
    if (u.params.y > 0.0 && ts.a < u.params.y) { discard; }
    baseCol = baseCol * ts.rgb;
  }
  let N = normalize(i.normalW);
  let L = normalize(u.lightDir.xyz);
  let ndl = select(max(dot(N, L), 0.0), 0.85, u.params.z > 0.5);
  let hemi = mix(vec3<f32>(0.22, 0.24, 0.28), vec3<f32>(0.48, 0.58, 0.72), N.y * 0.5 + 0.5);
  let col = baseCol * (hemi + vec3<f32>(1.20, 1.14, 1.02) * ndl);
  return vec4<f32>(pow(aces(col), vec3<f32>(1.0 / 2.2)), 1.0);
}
`;

async function main() {
  if (!navigator.gpu) { showError('Your browser does not support WebGPU. Use Chrome 113+, Edge 113+, or Firefox Nightly.'); return; }
  const adapter = await navigator.gpu.requestAdapter();
  if (!adapter) { showError('No WebGPU adapter found.'); return; }
  const device = await adapter.requestDevice();
  const ctx = canvas.getContext('webgpu');
  const format = navigator.gpu.getPreferredCanvasFormat();

  let depthTex = null;
  function resize() {
    canvas.width = Math.max(1, window.innerWidth * devicePixelRatio);
    canvas.height = Math.max(1, window.innerHeight * devicePixelRatio);
    ctx.configure({ device, format, alphaMode: 'opaque' });
    if (depthTex) depthTex.destroy();
    depthTex = device.createTexture({ size: [canvas.width, canvas.height], format: 'depth24plus', usage: GPUTextureUsage.RENDER_ATTACHMENT });
  }
  window.addEventListener('resize', resize);
  resize();

  const module = device.createShaderModule({ code: WGSL_SHADER });
  const pipeline = device.createRenderPipeline({
    layout: 'auto',
    vertex: {
      module, entryPoint: 'vs_main',
      buffers: [{
        arrayStride: 32,
        attributes: [
          { shaderLocation: 0, offset: 0,  format: 'float32x3' },
          { shaderLocation: 1, offset: 12, format: 'float32x3' },
          { shaderLocation: 2, offset: 24, format: 'float32x2' }
        ]
      }]
    },
    fragment: { module, entryPoint: 'fs_main', targets: [{ format }] },
    primitive: { topology: 'triangle-list', cullMode: 'none' },
    depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less' }
  });

  // White 1x1 fallback texture + linear & nearest (Pixel-Perfect) samplers
  const whiteTex = device.createTexture({ size: [1,1,1], format: 'rgba8unorm', usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
  device.queue.writeTexture({ texture: whiteTex }, new Uint8Array([255,255,255,255]), { bytesPerRow: 4 }, [1,1,1]);
  const linearSampler  = device.createSampler({ magFilter: 'linear',  minFilter: 'linear',  addressModeU: 'repeat', addressModeV: 'repeat' });
  const nearestSampler = device.createSampler({ magFilter: 'nearest', minFilter: 'nearest', addressModeU: 'clamp-to-edge', addressModeV: 'clamp-to-edge' });

  const texCache = new Map();
  async function loadAssetTexture(rawPath) {
    if (!rawPath) return null;
    const fname = rawPath.split(/[\\/]/).pop();
    if (!fname) return null;
    if (texCache.has(fname)) return texCache.get(fname);
    try {
      const resp = await fetch('assets/' + fname);
      if (!resp.ok) { texCache.set(fname, null); return null; }
      const bmp = await createImageBitmap(await resp.blob());
      const tex = device.createTexture({
        size: [bmp.width, bmp.height, 1], format: 'rgba8unorm',
        usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST | GPUTextureUsage.RENDER_ATTACHMENT
      });
      device.queue.copyExternalImageToTexture({ source: bmp }, { texture: tex }, [bmp.width, bmp.height]);
      texCache.set(fname, tex);
      return tex;
    } catch { texCache.set(fname, null); return null; }
  }

  function uploadMesh(m) {
    const vb = device.createBuffer({ size: m.vertices.byteLength, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
    device.queue.writeBuffer(vb, 0, m.vertices);
    const ib = device.createBuffer({ size: m.indices.byteLength, usage: GPUBufferUsage.INDEX | GPUBufferUsage.COPY_DST });
    device.queue.writeBuffer(ib, 0, m.indices);
    return { vb, ib, count: m.indices.length };
  }

  const cubeGpu = uploadMesh(buildCubeMesh());
  const quadGpu = uploadMesh(buildQuadMesh());
  const sceneData = await (await fetch('scene.strata.json')).json();

  const drawables = [];
  const terrains = [];
  const enemies = [];
  let player = null;

  for (const ent of (sceneData.entities || [])) {
    if (!ent.transform) continue;
    const pos = ent.transform.position || [0,0,0];
    const rot = ent.transform.rotation || [0,0,0];
    const scl = ent.transform.scale || [1,1,1];
    const name = ent.tag ? ent.tag.name : 'Entity';

    let meshGpu = cubeGpu, isSprite = false, pixelPerfect = false, alphaCutoff = 0.0;
    let col = (ent.material && ent.material.albedo) ? ent.material.albedo : [0.78, 0.80, 0.84];
    let texPath = (ent.material && ent.material.albedoMapPath) ? ent.material.albedoMapPath : '';
    let uvRect = [0, 0, 1, 1];

    if (ent.sprite2D) {
      isSprite = true;
      meshGpu = quadGpu;
      pixelPerfect = !!ent.sprite2D.pixelPerfect;
      alphaCutoff = ent.sprite2D.alphaCutoff || 0.35;
      texPath = ent.sprite2D.texturePath || '';
      const sz = ent.sprite2D.size || [1.6, 1.6];
      scl[0] = sz[0]; scl[1] = sz[1]; scl[2] = 1.0;
      const cols = Math.max(1, ent.sprite2D.gridCols || 1), rows = Math.max(1, ent.sprite2D.gridRows || 1);
      uvRect = [0, 0, 1.0 / cols, 1.0 / rows];
      col = [1, 1, 1];
    } else if (ent.mesh && (ent.mesh.sourcePath || '').startsWith('procedural://terrain?')) {
      const q = new URLSearchParams(ent.mesh.sourcePath.slice(21));
      const cfg = { res: parseInt(q.get('res')||'48',10), size: parseFloat(q.get('size')||'24'), height: parseFloat(q.get('height')||'3.2'), freq: parseFloat(q.get('freq')||'0.16'), seed: parseInt(q.get('seed')||'1337',10) };
      meshGpu = uploadMesh(buildTerrainMesh(cfg));
      terrains.push({ cfg, pos, scl });
    }

    const loadedTex = await loadAssetTexture(texPath);
    const ubo = device.createBuffer({ size: 256, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const bg = device.createBindGroup({
      layout: pipeline.getBindGroupLayout(0),
      entries: [
        { binding: 0, resource: { buffer: ubo } },
        { binding: 1, resource: pixelPerfect ? nearestSampler : linearSampler },
        { binding: 2, resource: (loadedTex || whiteTex).createView() }
      ]
    });

    const item = {
      name, pos: [...pos], initPos: [...pos], rot: [...rot], scl: [...scl], col: [...col],
      meshGpu, ubo, bg, vy: 0, grounded: true, isSprite, hasTex: !!loadedTex, alphaCutoff, uvRect,
      hp: ent.health ? (ent.health.maxHealth || 100) : 100, maxHp: ent.health ? (ent.health.maxHealth || 100) : 100,
      alive: true, atkCd: 0
    };
    drawables.push(item);
    if (name === 'Player' || ent.characterController) player = item;
    else if (ent.aiAgent) enemies.push(item);
  }

  let gameOver = false;
  function resetGame() {
    gameOver = false; overlayEl.style.display = 'none';
    if (player) { player.pos = [...player.initPos]; player.hp = player.maxHp; player.alive = true; player.vy = 0; }
    for (const en of enemies) { en.pos = [...en.initPos]; en.hp = en.maxHp; en.alive = true; en.atkCd = 0; }
  }
  restartBtn.addEventListener('click', resetGame);

  const keys = {};
  let attackQueued = false;
  window.addEventListener('keydown', e => { keys[e.code] = true; if (e.code === 'KeyF') attackQueued = true; });
  window.addEventListener('keyup', e => keys[e.code] = false);
  let camYaw = 0.0, camPitch = 0.35, dragging = false;
  canvas.addEventListener('mousedown', e => { if (e.button === 0) attackQueued = true; if (e.button === 2) dragging = true; });
  canvas.addEventListener('contextmenu', e => e.preventDefault());
  window.addEventListener('mouseup', () => dragging = false);
  window.addEventListener('mousemove', e => {
    if (!dragging) return;
    camYaw -= e.movementX * 0.005;
    camPitch = Math.max(-0.2, Math.min(1.2, camPitch + e.movementY * 0.005));
  });

  function sampleGround(wx, wz) {
    let best = 0.0;
    for (const t of terrains) {
      const lx = (wx - t.pos[0]) / (t.scl[0] || 1), lz = (wz - t.pos[2]) / (t.scl[2] || 1);
      const half = t.cfg.size * 0.5;
      if (lx >= -half && lx <= half && lz >= -half && lz <= half) {
        best = Math.max(best, t.pos[1] + sampleTerrainHeight(lx, lz, t.cfg) * (t.scl[1] || 1));
      }
    }
    return best;
  }

  let lastT = performance.now(), prevGpX = false;
  function frame(now) {
    const dt = Math.min(0.05, (now - lastT) * 0.001);
    lastT = now;

    let gpLX = 0, gpLY = 0, gpRX = 0, gpRY = 0, gpJump = false, gpAtk = false;
    const pads = navigator.getGamepads ? navigator.getGamepads() : [];
    for (const gp of pads) {
      if (!gp) continue;
      if (Math.abs(gp.axes[0]) > 0.18) gpLX = gp.axes[0];
      if (Math.abs(gp.axes[1]) > 0.18) gpLY = -gp.axes[1];
      if (Math.abs(gp.axes[2]) > 0.18) gpRX = gp.axes[2];
      if (Math.abs(gp.axes[3]) > 0.18) gpRY = -gp.axes[3];
      if (gp.buttons[0] && gp.buttons[0].pressed) gpJump = true;
      const xNow = !!(gp.buttons[2] && gp.buttons[2].pressed);
      if (xNow && !prevGpX) gpAtk = true;
      prevGpX = xNow;
      break;
    }
    camYaw -= gpRX * 2.4 * dt;
    camPitch = Math.max(-0.2, Math.min(1.2, camPitch + gpRY * 1.6 * dt));

    const fwdX = -Math.sin(camYaw), fwdZ = -Math.cos(camYaw);
    const rgtX =  Math.cos(camYaw), rgtZ = -Math.sin(camYaw);

    if (player && !gameOver) {
      const inF = (keys['KeyW'] ? 1 : 0) - (keys['KeyS'] ? 1 : 0) + gpLY;
      const inR = (keys['KeyD'] ? 1 : 0) - (keys['KeyA'] ? 1 : 0) + gpLX;
      let mx = fwdX * inF + rgtX * inR, mz = fwdZ * inF + rgtZ * inR;
      const ml = Math.hypot(mx, mz);
      if (ml > 1) { mx /= ml; mz /= ml; }
      player.pos[0] += mx * 6.0 * dt;
      player.pos[2] += mz * 6.0 * dt;
      if ((keys['Space'] || gpJump) && player.grounded) { player.vy = 7.5; player.grounded = false; playSfx('jump'); }
      player.vy -= 18.0 * dt;
      player.pos[1] += player.vy * dt;
      const gy = sampleGround(player.pos[0], player.pos[2]) + (player.isSprite ? 0.0 : player.scl[1] * 0.5);
      if (player.pos[1] <= gy) { player.pos[1] = gy; player.vy = 0; player.grounded = true; }

      if (attackQueued || gpAtk) {
        attackQueued = false; playSfx('attack');
        for (const en of enemies) {
          if (!en.alive) continue;
          if (Math.hypot(en.pos[0] - player.pos[0], en.pos[2] - player.pos[2]) <= 3.6) {
            en.hp -= 35; playSfx('hit');
            if (en.hp <= 0) { en.alive = false; }
          }
        }
      }

      let aliveCount = 0;
      for (const en of enemies) {
        if (!en.alive) continue;
        aliveCount++;
        const dx = player.pos[0] - en.pos[0], dz = player.pos[2] - en.pos[2];
        const dist = Math.hypot(dx, dz) || 1;
        if (dist > 1.7 && dist < 14.0) {
          en.pos[0] += (dx / dist) * 2.8 * dt;
          en.pos[2] += (dz / dist) * 2.8 * dt;
        } else if (dist <= 1.9) {
          en.atkCd -= dt;
          if (en.atkCd <= 0) { en.atkCd = 1.1; player.hp = Math.max(0, player.hp - 12); playSfx('hit'); }
        }
        en.pos[1] = sampleGround(en.pos[0], en.pos[2]) + (en.isSprite ? 0.0 : en.scl[1] * 0.5);
      }

      hpBarEl.style.width = `${Math.max(0, (player.hp / player.maxHp) * 100)}%`;
      gameStatsEl.textContent = `HP: ${Math.round(player.hp)} / ${player.maxHp} | Enemies: ${aliveCount}`;
      if (player.hp <= 0) { gameOver = true; ovTitleEl.textContent = 'Game Over'; overlayEl.style.display = 'flex'; }
      else if (enemies.length > 0 && aliveCount === 0) { gameOver = true; ovTitleEl.textContent = 'Victory!'; playSfx('win'); overlayEl.style.display = 'flex'; }
    }

    const focus = player ? player.pos : [0, 1, 0];
    const camDist = 9.0;
    const eye = [focus[0] - fwdX * camDist * Math.cos(camPitch), focus[1] + 2.4 + Math.sin(camPitch) * camDist, focus[2] - fwdZ * camDist * Math.cos(camPitch)];
    const proj = mat4Perspective(Math.PI / 3, canvas.width / canvas.height, 0.1, 300.0);
    const view = mat4LookAt(eye, [focus[0], focus[1] + 1.0, focus[2]], [0, 1, 0]);
    const vp = mat4Mul(proj, view);

    const enc = device.createCommandEncoder();
    const pass = enc.beginRenderPass({
      colorAttachments: [{ view: ctx.getCurrentTexture().createView(), clearValue: { r: 0.42, g: 0.58, b: 0.78, a: 1.0 }, loadOp: 'clear', storeOp: 'store' }],
      depthStencilAttachment: { view: depthTex.createView(), depthClearValue: 1.0, depthLoadOp: 'clear', depthStoreOp: 'store' }
    });
    pass.setPipeline(pipeline);

    const uData = new Float32Array(48);
    for (const d of drawables) {
      if (!d.alive) continue;
      const rot = d.isSprite ? [0, camYaw, 0] : d.rot;
      const model = mat4TRS(d.pos, rot, d.scl);
      uData.set(mat4Mul(vp, model), 0);
      uData.set(model, 16);
      uData.set([d.col[0], d.col[1], d.col[2], 1.0], 32);
      uData.set([0.45, 0.85, 0.35, 0.0], 36);
      uData.set(d.uvRect, 40);
      uData.set([d.hasTex ? 1.0 : 0.0, d.alphaCutoff, d.isSprite ? 1.0 : 0.0, 0.0], 44);
      device.queue.writeBuffer(d.ubo, 0, uData);
      pass.setBindGroup(0, d.bg);
      pass.setVertexBuffer(0, d.meshGpu.vb);
      pass.setIndexBuffer(d.meshGpu.ib, 'uint32');
      pass.drawIndexed(d.meshGpu.count);
    }
    pass.end();
    device.queue.submit([enc.finish()]);
    statsEl.textContent = `Entities: ${drawables.length} | FPS: ${Math.round(1 / Math.max(dt, 0.001))} | WebGPU v2`;
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);
}

main().catch(e => showError(String(e)));
)JS";
    }
};

} // namespace StrataEngine::Assets
