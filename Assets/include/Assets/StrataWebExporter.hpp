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

        // 2. Copy referenced textures/sprites into assets/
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

        // 3. Write index.html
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
  #hud { position: fixed; top: 14px; left: 16px; background: rgba(14,18,26,0.78); padding: 10px 14px; border-radius: 8px; border: 1px solid rgba(110,165,255,0.28); font-size: 13px; line-height: 1.5; pointer-events: none; }
  #err { position: fixed; inset: 0; display: none; align-items: center; justify-content: center; background: rgba(10,12,18,0.94); padding: 24px; text-align: center; }
</style>
</head>
<body>
<canvas id="strataCanvas"></canvas>
<div id="hud">
  <div><strong id="title">)HTML" << gameTitle << R"HTML(</strong> &mdash; WebGPU Runtime</div>
  <div>WASD / Left Stick: Move (Camera-Relative) &bull; Space / A: Jump &bull; Mouse / Right Stick: Look</div>
  <div id="stats">Initializing WebGPU...</div>
</div>
<div id="err"><div><h2>WebGPU Not Available</h2><p id="errMsg" style="margin-top:8px;opacity:0.85"></p></div></div>
<script type="module" src="strata_webgpu.js"></script>
</body>
</html>
)HTML";
        }

        // 4. Write strata_webgpu.js (WebGPU + WGSL PBR + Procedural Terrain + Camera-Relative WASD/Gamepad)
        {
            std::ofstream f(outDir / "strata_webgpu.js");
            f << GetWebGpuRuntimeJS();
        }

        // 5. Write run_web_server.bat for one-click local testing
        {
            std::ofstream f(outDir / "run_web_server.bat");
            f << "@echo off\r\n"
              << "echo Starting StrataEngine WebGPU local server at http://localhost:8080 ...\r\n"
              << "start http://localhost:8080\r\n"
              << "python -m http.server 8080\r\n";
        }

        res.success   = true;
        res.outputDir = outDir.string();
        res.message   = "WebGPU build exported to: " + outDir.string();
        return res;
    }

private:
    static const char* GetWebGpuRuntimeJS() noexcept {
        return R"JS(
// StrataEngine WebGPU Browser Runtime (WGSL PBR + Procedural Terrain + Camera-Relative Controls + Gamepad)
const canvas = document.getElementById('strataCanvas');
const statsEl = document.getElementById('stats');
const errBox = document.getElementById('err');
const errMsg = document.getElementById('errMsg');

function showError(msg) {
  errMsg.textContent = msg;
  errBox.style.display = 'flex';
}

// --- Minimal Mat4 helpers (column-major, WebGPU Z in [0,1]) ---
function mat4Identity() { return new Float32Array([1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]); }
function mat4Mul(a, b) {
  const o = new Float32Array(16);
  for (let c = 0; c < 4; c++)
    for (let r = 0; r < 4; r++)
      o[c*4+r] = a[0*4+r]*b[c*4+0] + a[1*4+r]*b[c*4+1] + a[2*4+r]*b[c*4+2] + a[3*4+r]*b[c*4+3];
  return o;
}
function mat4Perspective(fovRad, aspect, near, far) {
  const f = 1.0 / Math.tan(fovRad * 0.5);
  const nf = 1.0 / (near - far);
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
    -(xx*eye[0]+xy*eye[1]+xz*eye[2]),
    -(yx*eye[0]+yy*eye[1]+yz*eye[2]),
    -(zx*eye[0]+zy*eye[1]+zz*eye[2]), 1
  ]);
}
function mat4TRS(pos, rot, scl) {
  const cx = Math.cos(rot[0]), sx = Math.sin(rot[0]);
  const cy = Math.cos(rot[1]), sy = Math.sin(rot[1]);
  const cz = Math.cos(rot[2]), sz = Math.sin(rot[2]);
  const m = new Float32Array(16);
  m[0] = (cy*cz)*scl[0];                  m[1] = (cy*sz)*scl[0];                  m[2] = (-sy)*scl[0];     m[3] = 0;
  m[4] = (sx*sy*cz - cx*sz)*scl[1];       m[5] = (sx*sy*sz + cx*cz)*scl[1];       m[6] = (sx*cy)*scl[1];   m[7] = 0;
  m[8] = (cx*sy*cz + sx*sz)*scl[2];       m[9] = (cx*sy*sz - sx*cz)*scl[2];       m[10] = (cx*cy)*scl[2];  m[11] = 0;
  m[12] = pos[0]; m[13] = pos[1]; m[14] = pos[2]; m[15] = 1;
  return m;
}

// --- Procedural Terrain FBM (matches ProceduralTerrainAndPCG.hpp) ---
function hashU32(x) {
  x = Math.imul(x ^ (x >>> 16), 0x7feb352d) >>> 0;
  x = Math.imul(x ^ (x >>> 15), 0x846ca68b) >>> 0;
  return (x ^ (x >>> 16)) >>> 0;
}
function hash2D(ix, iz, seed) {
  const h = hashU32((Math.imul(ix, 374761393) + Math.imul(iz, 668265263) + Math.imul(seed, 1442695041)) >>> 0);
  return (h & 0x00ffffff) / 0x01000000;
}
function valueNoise2D(x, z, seed) {
  const x0 = Math.floor(x), z0 = Math.floor(z);
  const fx = x - x0, fz = z - z0;
  const u = fx*fx*(3 - 2*fx), v = fz*fz*(3 - 2*fz);
  const n00 = hash2D(x0, z0, seed), n10 = hash2D(x0+1, z0, seed);
  const n01 = hash2D(x0, z0+1, seed), n11 = hash2D(x0+1, z0+1, seed);
  return (n00 + (n10 - n00)*u) + ((n01 + (n11 - n01)*u) - (n00 + (n10 - n00)*u))*v;
}
function sampleTerrainHeight(wx, wz, cfg) {
  let amp = 1.0, freq = cfg.freq, sum = 0.0, norm = 0.0;
  for (let oct = 0; oct < 4; oct++) {
    sum += valueNoise2D(wx*freq, wz*freq, (cfg.seed + oct*97) >>> 0) * amp;
    norm += amp; amp *= 0.5; freq *= 2.05;
  }
  return ((norm > 1e-5 ? sum / norm : 0) - 0.35) * cfg.height;
}

function buildCubeMesh() {
  const V = [
    // pos(3), norm(3)
    -0.5,-0.5, 0.5, 0,0,1,   0.5,-0.5, 0.5, 0,0,1,   0.5, 0.5, 0.5, 0,0,1,  -0.5, 0.5, 0.5, 0,0,1,
     0.5,-0.5,-0.5, 0,0,-1, -0.5,-0.5,-0.5, 0,0,-1, -0.5, 0.5,-0.5, 0,0,-1,  0.5, 0.5,-0.5, 0,0,-1,
    -0.5, 0.5, 0.5, 0,1,0,   0.5, 0.5, 0.5, 0,1,0,   0.5, 0.5,-0.5, 0,1,0,  -0.5, 0.5,-0.5, 0,1,0,
    -0.5,-0.5,-0.5, 0,-1,0,  0.5,-0.5,-0.5, 0,-1,0,  0.5,-0.5, 0.5, 0,-1,0, -0.5,-0.5, 0.5, 0,-1,0,
     0.5,-0.5, 0.5, 1,0,0,   0.5,-0.5,-0.5, 1,0,0,   0.5, 0.5,-0.5, 1,0,0,   0.5, 0.5, 0.5, 1,0,0,
    -0.5,-0.5,-0.5,-1,0,0,  -0.5,-0.5, 0.5,-1,0,0,  -0.5, 0.5, 0.5,-1,0,0,  -0.5, 0.5,-0.5,-1,0,0
  ];
  const I = [];
  for (let f = 0; f < 6; f++) { const b = f*4; I.push(b,b+1,b+2, b,b+2,b+3); }
  return { vertices: new Float32Array(V), indices: new Uint32Array(I) };
}

function buildTerrainMesh(cfg) {
  const res = Math.max(8, Math.min(96, cfg.res));
  const half = cfg.size * 0.5, step = cfg.size / (res - 1);
  const verts = new Float32Array(res * res * 6);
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

const WGSL_SHADER = `
struct Uniforms {
  mvp      : mat4x4<f32>,
  model    : mat4x4<f32>,
  albedo   : vec4<f32>,
  lightDir : vec4<f32>,
};
@group(0) @binding(0) var<uniform> u : Uniforms;

struct VSOut {
  @builtin(position) pos : vec4<f32>,
  @location(0) normalW   : vec3<f32>,
};

@vertex fn vs_main(@location(0) pos : vec3<f32>, @location(1) norm : vec3<f32>) -> VSOut {
  var o : VSOut;
  o.pos = u.mvp * vec4<f32>(pos, 1.0);
  o.normalW = normalize((u.model * vec4<f32>(norm, 0.0)).xyz);
  return o;
}

fn aces(x : vec3<f32>) -> vec3<f32> {
  return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), vec3<f32>(0.0), vec3<f32>(1.0));
}

@fragment fn fs_main(i : VSOut) -> @location(0) vec4<f32> {
  let N = normalize(i.normalW);
  let L = normalize(u.lightDir.xyz);
  let ndl = max(dot(N, L), 0.0);
  let hemi = mix(vec3<f32>(0.18, 0.20, 0.24), vec3<f32>(0.42, 0.52, 0.68), N.y * 0.5 + 0.5);
  let col = u.albedo.rgb * (hemi + vec3<f32>(1.25, 1.18, 1.05) * ndl);
  return vec4<f32>(pow(aces(col), vec3<f32>(1.0 / 2.2)), 1.0);
}
`;

async function main() {
  if (!navigator.gpu) {
    showError('Your browser does not support WebGPU. Use Chrome 113+, Edge 113+, or Firefox Nightly.');
    return;
  }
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
        arrayStride: 24,
        attributes: [
          { shaderLocation: 0, offset: 0, format: 'float32x3' },
          { shaderLocation: 1, offset: 12, format: 'float32x3' }
        ]
      }]
    },
    fragment: { module, entryPoint: 'fs_main', targets: [{ format }] },
    primitive: { topology: 'triangle-list', cullMode: 'none' },
    depthStencil: { format: 'depth24plus', depthWriteEnabled: true, depthCompare: 'less' }
  });

  function uploadMesh(m) {
    const vb = device.createBuffer({ size: m.vertices.byteLength, usage: GPUBufferUsage.VERTEX | GPUBufferUsage.COPY_DST });
    device.queue.writeBuffer(vb, 0, m.vertices);
    const ib = device.createBuffer({ size: m.indices.byteLength, usage: GPUBufferUsage.INDEX | GPUBufferUsage.COPY_DST });
    device.queue.writeBuffer(ib, 0, m.indices);
    return { vb, ib, count: m.indices.length };
  }

  const cubeGpu = uploadMesh(buildCubeMesh());
  const sceneResp = await fetch('scene.strata.json');
  const sceneData = await sceneResp.json();

  const drawables = [];
  const terrains = [];
  let player = null;

  for (const ent of (sceneData.entities || [])) {
    if (!ent.transform) continue;
    const pos = ent.transform.position || [0,0,0];
    const rot = ent.transform.rotation || [0,0,0];
    const scl = ent.transform.scale || [1,1,1];
    const col = (ent.material && ent.material.albedo) ? ent.material.albedo : [0.75, 0.78, 0.82];
    const name = ent.tag ? ent.tag.name : 'Entity';

    let meshGpu = cubeGpu;
    const srcPath = ent.mesh ? (ent.mesh.sourcePath || '') : '';
    if (srcPath.startsWith('procedural://terrain?')) {
      const q = new URLSearchParams(srcPath.slice(21));
      const cfg = {
        res: parseInt(q.get('res') || '48', 10),
        size: parseFloat(q.get('size') || '24'),
        height: parseFloat(q.get('height') || '3.2'),
        freq: parseFloat(q.get('freq') || '0.16'),
        seed: parseInt(q.get('seed') || '1337', 10)
      };
      meshGpu = uploadMesh(buildTerrainMesh(cfg));
      terrains.push({ cfg, pos, scl });
    }

    const ubo = device.createBuffer({ size: 256, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
    const bg = device.createBindGroup({ layout: pipeline.getBindGroupLayout(0), entries: [{ binding: 0, resource: { buffer: ubo } }] });
    const item = { name, pos: [...pos], rot: [...rot], scl: [...scl], col: [...col], meshGpu, ubo, bg, vy: 0, grounded: true };
    drawables.push(item);
    if (name === 'Player' || ent.characterController) player = item;
  }

  const keys = {};
  window.addEventListener('keydown', e => keys[e.code] = true);
  window.addEventListener('keyup', e => keys[e.code] = false);
  let camYaw = 0.0, camPitch = 0.35, dragging = false;
  canvas.addEventListener('mousedown', () => dragging = true);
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

  let lastT = performance.now();
  function frame(now) {
    const dt = Math.min(0.05, (now - lastT) * 0.001);
    lastT = now;

    // Poll Browser Gamepad API
    let gpLX = 0, gpLY = 0, gpRX = 0, gpRY = 0, gpJump = false;
    const pads = navigator.getGamepads ? navigator.getGamepads() : [];
    for (const gp of pads) {
      if (!gp) continue;
      if (Math.abs(gp.axes[0]) > 0.18) gpLX = gp.axes[0];
      if (Math.abs(gp.axes[1]) > 0.18) gpLY = -gp.axes[1];
      if (Math.abs(gp.axes[2]) > 0.18) gpRX = gp.axes[2];
      if (Math.abs(gp.axes[3]) > 0.18) gpRY = -gp.axes[3];
      if (gp.buttons[0] && gp.buttons[0].pressed) gpJump = true;
      break;
    }
    camYaw -= gpRX * 2.4 * dt;
    camPitch = Math.max(-0.2, Math.min(1.2, camPitch + gpRY * 1.6 * dt));

    const fwdX = -Math.sin(camYaw), fwdZ = -Math.cos(camYaw);
    const rgtX =  Math.cos(camYaw), rgtZ = -Math.sin(camYaw);

    if (player) {
      const inF = (keys['KeyW'] ? 1 : 0) - (keys['KeyS'] ? 1 : 0) + gpLY;
      const inR = (keys['KeyD'] ? 1 : 0) - (keys['KeyA'] ? 1 : 0) + gpLX;
      let mx = fwdX * inF + rgtX * inR, mz = fwdZ * inF + rgtZ * inR;
      const ml = Math.hypot(mx, mz);
      if (ml > 1) { mx /= ml; mz /= ml; }
      player.pos[0] += mx * 6.0 * dt;
      player.pos[2] += mz * 6.0 * dt;
      if ((keys['Space'] || gpJump) && player.grounded) { player.vy = 7.5; player.grounded = false; }
      player.vy -= 18.0 * dt;
      player.pos[1] += player.vy * dt;
      const gy = sampleGround(player.pos[0], player.pos[2]) + player.scl[1] * 0.5;
      if (player.pos[1] <= gy) { player.pos[1] = gy; player.vy = 0; player.grounded = true; }
    }

    const focus = player ? player.pos : [0, 1, 0];
    const camDist = 9.0;
    const eye = [
      focus[0] - fwdX * camDist * Math.cos(camPitch),
      focus[1] + 2.2 + Math.sin(camPitch) * camDist,
      focus[2] - fwdZ * camDist * Math.cos(camPitch)
    ];
    const proj = mat4Perspective(Math.PI / 3, canvas.width / canvas.height, 0.1, 300.0);
    const view = mat4LookAt(eye, [focus[0], focus[1] + 1.0, focus[2]], [0, 1, 0]);
    const vp = mat4Mul(proj, view);

    const enc = device.createCommandEncoder();
    const pass = enc.beginRenderPass({
      colorAttachments: [{
        view: ctx.getCurrentTexture().createView(),
        clearValue: { r: 0.42, g: 0.58, b: 0.78, a: 1.0 },
        loadOp: 'clear', storeOp: 'store'
      }],
      depthStencilAttachment: {
        view: depthTex.createView(), depthClearValue: 1.0, depthLoadOp: 'clear', depthStoreOp: 'store'
      }
    });
    pass.setPipeline(pipeline);

    const uData = new Float32Array(40);
    for (const d of drawables) {
      const model = mat4TRS(d.pos, d.rot, d.scl);
      const mvp = mat4Mul(vp, model);
      uData.set(mvp, 0);
      uData.set(model, 16);
      uData.set([d.col[0], d.col[1], d.col[2], 1.0], 32);
      uData.set([0.45, 0.85, 0.35, 0.0], 36);
      device.queue.writeBuffer(d.ubo, 0, uData);
      pass.setBindGroup(0, d.bg);
      pass.setVertexBuffer(0, d.meshGpu.vb);
      pass.setIndexBuffer(d.meshGpu.ib, 'uint32');
      pass.drawIndexed(d.meshGpu.count);
    }
    pass.end();
    device.queue.submit([enc.finish()]);
    statsEl.textContent = `Entities: ${drawables.length} | FPS: ${Math.round(1 / Math.max(dt, 0.001))} | WebGPU Active`;
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);
}

main().catch(e => showError(String(e)));
)JS";
    }
};

} // namespace StrataEngine::Assets
