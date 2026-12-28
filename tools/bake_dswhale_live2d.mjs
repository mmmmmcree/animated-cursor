// Offline Live2D sprite & layer baker for Alps-Link/deepseek-whale-Desktop-pet.
// Zero npm dependencies: uses Node built-ins + headless Microsoft Edge WebGL.
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));

function parseArgs(argv) {
  const out = { mode: 'inspect' };
  for (let i = 2; i < argv.length; i++) {
    const a = argv[i];
    if (a.startsWith('--') && i + 1 < argv.length && !argv[i + 1].startsWith('--')) {
      out[a.slice(2)] = argv[++i];
    } else if (a.startsWith('--')) {
      out[a.slice(2)] = true;
    }
  }
  return out;
}

const args = parseArgs(process.argv);
const mode = args.mode || 'inspect';
const viewerDir = path.resolve(args.viewer || '');
const libsDir = path.resolve(args.libs || '');
const outDir = path.resolve(args.out || path.join(__dirname, '..', 'build-win', 'live2d_bake'));
const edgePath = args.edge || 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const angleBackend = args.angle || 'd3d11';

if (!viewerDir || !fs.existsSync(viewerDir)) {
  console.error('Missing --viewer <path-to-live2d_viewer>');
  process.exit(1);
}
if (!libsDir || !fs.existsSync(libsDir)) {
  console.error('Missing --libs <path-to-cubism_libs>');
  process.exit(1);
}
fs.mkdirSync(outDir, { recursive: true });

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
  '.moc3': 'application/octet-stream',
  '.txt': 'text/plain; charset=utf-8',
  '.md': 'text/plain; charset=utf-8',
};

const BAKE_HTML = `<!doctype html>
<html>
<head>
<meta charset="utf-8">
<style>html,body{margin:0;padding:0;background:transparent;overflow:hidden;}</style>
<script src="/libs/live2dcubismcore.min.js"></script>
<script src="/libs/pixi.min.js"></script>
<script src="/libs/cubism4.min.js"></script>
</head>
<body>
<script>
const MODE = __MODE__;
const SIZE = 1024;
const OUT_H = 256;
const PAD = 8;

async function postLog(msg) {
  try {
    await fetch('/log', { method: 'POST', body: String(msg) });
  } catch {}
}

async function saveCanvasPng(name, canvas) {
  const dataUrl = canvas.toDataURL('image/png');
  const r = await fetch('/save?name=' + encodeURIComponent(name), {
    method: 'POST',
    headers: { 'Content-Type': 'text/plain' },
    body: dataUrl,
  });
  if (!r.ok) throw new Error('Failed saving ' + name);
}

async function saveText(name, text) {
  const r = await fetch('/save-text?name=' + encodeURIComponent(name), {
    method: 'POST',
    headers: { 'Content-Type': 'text/plain; charset=utf-8' },
    body: text,
  });
  if (!r.ok) throw new Error('Failed saving text ' + name);
}

function make2d(w, h) {
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  return c;
}

function computeBBox(canvas, alphaThresh = 8) {
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  const img = ctx.getImageData(0, 0, canvas.width, canvas.height);
  const d = img.data;
  const w = canvas.width, h = canvas.height;
  let minX = w, minY = h, maxX = -1, maxY = -1;
  let opaqueCount = 0;
  for (let y = 0; y < h; y++) {
    const row = y * w * 4;
    for (let x = 0; x < w; x++) {
      if (d[row + x * 4 + 3] >= alphaThresh) {
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
        opaqueCount++;
      }
    }
  }
  return { minX, minY, maxX, maxY, opaqueCount };
}

function setParam(core, id, val) {
  if (typeof core.setParameterValueById === 'function') {
    const idx = core.getParameterIndex(id);
    if (idx >= 0) core.setParameterValueById(id, val);
    return idx >= 0;
  }
  const idx = core.getParameterIndex(id);
  if (idx >= 0) core.setParameterValueByIndex(idx, val);
  return idx >= 0;
}

function getAllParams(core) {
  if (core._parameterIds) return Array.from(core._parameterIds);
  if (core._model && core._model.parameters && core._model.parameters.ids) {
    return Array.from(core._model.parameters.ids);
  }
  return [];
}

function getAllParts(core) {
  if (core._partIds) return Array.from(core._partIds);
  if (core._model && core._model.parts && core._model.parts.ids) {
    return Array.from(core._model.parts.ids);
  }
  return [];
}

function getAllDrawables(core) {
  const ids = core._drawableIds || (core._model && core._model.drawables && core._model.drawables.ids) || [];
  return Array.from(ids).map((id, index) => ({ index, id }));
}

function setPartOpacity(core, id, op) {
  if (typeof core.setPartOpacityById === 'function') {
    const idx = core.getPartIndex(id);
    if (idx >= 0) core.setPartOpacityById(id, op);
    return idx >= 0;
  }
  const idx = core.getPartIndex(id);
  if (idx >= 0) core.setPartOpacityByIndex(idx, op);
  return idx >= 0;
}

function savePartOpacities(core) {
  const n = core.getPartCount();
  const arr = new Float32Array(n);
  for (let i = 0; i < n; i++) arr[i] = core.getPartOpacityByIndex(i);
  return arr;
}

function restorePartOpacities(core, arr) {
  for (let i = 0; i < arr.length; i++) core.setPartOpacityByIndex(i, arr[i]);
}

function saveParamValues(core) {
  const n = core.getParameterCount();
  const arr = new Float32Array(n);
  for (let i = 0; i < n; i++) arr[i] = core.getParameterValueByIndex(i);
  return arr;
}

function restoreParamValues(core, arr) {
  for (let i = 0; i < arr.length; i++) core.setParameterValueByIndex(i, arr[i]);
}

function setSoloParts(core, targetIds) {
  const parts = core._model && core._model.parts;
  const count = core.getPartCount();
  if (!parts || !parts.parentPartIndices) return false;
  const keep = new Uint8Array(count);
  const idList = getAllParts(core);
  let matched = 0;
  for (const tid of targetIds) {
    const idx = idList.indexOf(tid);
    if (idx < 0) continue;
    matched++;
    // Keep target part AND all its descendants AND all its ancestors.
    const stack = [idx];
    while (stack.length > 0) {
      const cur = stack.pop();
      if (keep[cur]) continue;
      keep[cur] = 1;
      for (let c = 0; c < count; c++) {
        if (parts.parentPartIndices[c] === cur && !keep[c]) stack.push(c);
      }
    }
    let p = parts.parentPartIndices[idx];
    while (p >= 0 && p < count) {
      keep[p] = 1;
      p = parts.parentPartIndices[p];
    }
  }
  if (matched === 0) return false;
  for (let i = 0; i < count; i++) {
    core.setPartOpacityByIndex(i, keep[i] ? 1.0 : 0.0);
  }
  return true;
}

function renderOnce(app, model, core, opts = {}) {
  if (opts.updateModel) {
    core.update();
    if (model.internalModel.physics) {
      model.internalModel.physics.evaluate(core, 1 / 60);
    }
    core.update();
  } else {
    // Call internal model update with zero motion drift so our exact parameters stick.
    core.update();
    if (model.internalModel.physics && opts.physicsSteps) {
      for (let k = 0; k < opts.physicsSteps; k++) {
        model.internalModel.physics.evaluate(core, 1 / 60);
        core.update();
      }
    }
  }
  // Force Pixi Live2DModel to re-read vertex/opacity buffers from coreModel.
  app.renderer.render(app.stage);
  const c2d = make2d(SIZE, SIZE);
  const ctx = c2d.getContext('2d');
  ctx.clearRect(0, 0, SIZE, SIZE);
  ctx.drawImage(app.view, 0, 0);
  return c2d;
}

function fitAndCenterModel(app, model, scaleMul = 0.88, yBias = 0) {
  const lw = model.internalModel.originalWidth;
  const lh = model.internalModel.originalHeight;
  model.anchor.set(0.5, 0.5);
  const baseScale = Math.min(SIZE / lw, SIZE / lh) * scaleMul;
  model.scale.set(baseScale);
  model.position.set(SIZE * 0.5, SIZE * 0.5 + yBias);
}

function autoFrame(app, model, core, initialScaleMul = 0.85, yBias = 0) {
  fitAndCenterModel(app, model, initialScaleMul, yBias);
  let c = renderOnce(app, model, core, { physicsSteps: 4 });
  let bb = computeBBox(c, 16);
  if (bb.opaqueCount < 200) return { c, bb };
  const bw = bb.maxX - bb.minX + 1;
  const bh = bb.maxY - bb.minY + 1;
  const target = SIZE * 0.82;
  const factor = Math.min(target / bw, target / bh);
  model.scale.set(model.scale.x * factor);
  const cx = (bb.minX + bb.maxX + 1) * 0.5;
  const cy = (bb.minY + bb.maxY + 1) * 0.5;
  model.position.set(model.position.x + (SIZE * 0.5 - cx) * factor,
                     model.position.y + (SIZE * 0.5 - cy) * factor);
  c = renderOnce(app, model, core, { physicsSteps: 2 });
  bb = computeBBox(c, 16);
  return { c, bb };
}

function cropScaleCanvas(src, bbox, targetW, targetH, destX0, destY0, destW, destH) {
  const dst = make2d(targetW, targetH);
  const ctx = dst.getContext('2d');
  ctx.clearRect(0, 0, targetW, targetH);
  ctx.imageSmoothingEnabled = true;
  ctx.imageSmoothingQuality = 'high';
  ctx.drawImage(src, bbox.minX, bbox.minY, bbox.maxX - bbox.minX + 1, bbox.maxY - bbox.minY + 1,
                destX0, destY0, destW, destH);
  return dst;
}

function diffMaskCanvas(fullC, withoutPartC) {
  // Pixels that disappear (alpha drop > 18) or change strongly when a part/param is hidden.
  const w = fullC.width, h = fullC.height;
  const fCtx = fullC.getContext('2d', { willReadFrequently: true });
  const wCtx = withoutPartC.getContext('2d', { willReadFrequently: true });
  const fD = fCtx.getImageData(0, 0, w, h).data;
  const wD = wCtx.getImageData(0, 0, w, h).data;
  const out = make2d(w, h);
  const oCtx = out.getContext('2d');
  const oImg = oCtx.createImageData(w, h);
  const oD = oImg.data;
  let count = 0;
  for (let i = 0; i < w * h * 4; i += 4) {
    const fa = fD[i + 3];
    const wa = wD[i + 3];
    const da = fa - wa;
    if (fa > 16 && da > 20) {
      oD[i] = fD[i];
      oD[i + 1] = fD[i + 1];
      oD[i + 2] = fD[i + 2];
      oD[i + 3] = Math.min(255, da);
      count++;
    }
  }
  oCtx.putImageData(oImg, 0, 0);
  return { canvas: out, count };
}

function subtractCanvasByAlpha(fullC, partC) {
  // Keep fullC pixels except where partC covers opaque alpha; if fullC and partC both have pixels,
  // simply return fullC without partC alpha contribution. Better to re-render with hidden part when possible!
  const w = fullC.width, h = fullC.height;
  const fD = fullC.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, w, h).data;
  const pD = partC.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, w, h).data;
  const out = make2d(w, h);
  const oCtx = out.getContext('2d');
  const oImg = oCtx.createImageData(w, h);
  const oD = oImg.data;
  for (let i = 0; i < w * h * 4; i += 4) {
    const fa = fD[i + 3];
    const pa = pD[i + 3];
    if (fa > 0 && pa < 200) {
      oD[i] = fD[i];
      oD[i + 1] = fD[i + 1];
      oD[i + 2] = fD[i + 2];
      oD[i + 3] = fa;
    }
  }
  oCtx.putImageData(oImg, 0, 0);
  return out;
}

function drawChecker(ctx, x, y, w, h, light = true) {
  const s = 16;
  const c0 = light ? '#f0f0f0' : '#2c2f3a';
  const c1 = light ? '#dcdcdc' : '#232630';
  for (let yy = 0; yy < h; yy += s) {
    for (let xx = 0; xx < w; xx += s) {
      ctx.fillStyle = (((xx / s) + (yy / s)) & 1) ? c0 : c1;
      ctx.fillRect(x + xx, y + yy, Math.min(s, w - xx), Math.min(s, h - yy));
    }
  }
}

function computeRootAnchor(partCanvas, bodyCanvas) {
  const w = partCanvas.width, h = partCanvas.height;
  const pD = partCanvas.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, w, h).data;
  const bD = bodyCanvas.getContext('2d', { willReadFrequently: true }).getImageData(0, 0, w, h).data;
  // Find body bbox center
  let bx0 = w, by0 = h, bx1 = -1, by1 = -1;
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      if (bD[(y * w + x) * 4 + 3] >= 32) {
        if (x < bx0) bx0 = x;
        if (x > bx1) bx1 = x;
        if (y < by0) by0 = y;
        if (y > by1) by1 = y;
      }
    }
  }
  const bcx = (bx0 + bx1) * 0.5;
  const bcy = by0 + (by1 - by0) * 0.60;
  let bestX = bcx, bestY = bcy, bestDist = 1e18;
  let overlapSumX = 0, overlapSumY = 0, overlapN = 0;
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const idx = (y * w + x) * 4 + 3;
      if (pD[idx] < 32) continue;
      if (bD[idx] >= 32) {
        overlapSumX += x + 0.5;
        overlapSumY += y + 0.5;
        overlapN++;
      } else {
        const d2 = (x + 0.5 - bcx) ** 2 + (y + 0.5 - bcy) ** 2;
        if (d2 < bestDist) {
          bestDist = d2;
          bestX = x + 0.5;
          bestY = y + 0.5;
        }
      }
    }
  }
  if (overlapN >= 4) {
    return { x: overlapSumX / overlapN / w, y: overlapSumY / overlapN / h };
  }
  return { x: bestX / w, y: bestY / h };
}

function unionBBox(boxes) {
  let minX = 1e9, minY = 1e9, maxX = -1, maxY = -1;
  for (const b of boxes) {
    if (!b || b.opaqueCount < 10) continue;
    if (b.minX < minX) minX = b.minX;
    if (b.minY < minY) minY = b.minY;
    if (b.maxX > maxX) maxX = b.maxX;
    if (b.maxY > maxY) maxY = b.maxY;
  }
  return { minX, minY, maxX, maxY, valid: maxX >= minX && maxY >= minY };
}

async function runInspect() {
  const app = new PIXI.Application({
    width: SIZE, height: SIZE,
    backgroundAlpha: 0,
    preserveDrawingBuffer: true,
    antialias: true,
    resolution: 1,
    autoStart: false,
  });
  app.renderer.autoDensity = false;

  const specs = [
    { key: 'small', url: '/viewer/forms/small/small.model3.json', setup: (c) => {
      setParam(c, 'Param89', 1.0); setParam(c, 'Param100', 0.0); setParam(c, 'Param101', 0.0);
    }},
    { key: 'medium', url: '/viewer/forms/medium/medium.model3.json', setup: (c) => {
      setParam(c, 'Paramcol_3', 1.0);
    }},
    { key: 'whale', url: '/viewer/model/c_0120.model3.json', setup: (c) => {
      setParam(c, 'point', 0.0);
    }},
    { key: 'whale_nodesk', url: '/viewer/model/c_0120.model3.json', setup: (c) => {
      setParam(c, 'point', 0.0);
      for (const pid of ['Part37','Part35','Part18','Part21','Part109','Part133','Part10','Part15','Part112','Part22','Part114','Part122','Part123']) {
        setPartOpacity(c, pid, 0.0);
      }
      setParam(c, 'parfait', 1.0);
    }},
    { key: 'adult', url: '/viewer/forms/adult/adult.model3.json', setup: (c) => {} },
  ];

  const meta = {};
  const previews = [];
  for (const sp of specs) {
    await postLog('Loading ' + sp.key);
    const model = await PIXI.live2d.Live2DModel.from(sp.url, { autoInteract: false, autoUpdate: false });
    app.stage.removeChildren();
    app.stage.addChild(model);
    const core = model.internalModel.coreModel;
    core.loadParameters();
    sp.setup(core);
    // Disable built-in mouse/eye random updates during deterministic bake
    const { c, bb } = autoFrame(app, model, core, 0.85, 0);
    await saveCanvasPng('inspect_' + sp.key + '.png', c);
    previews.push({ key: sp.key, canvas: c, bb });

    meta[sp.key] = {
      originalWidth: model.internalModel.originalWidth,
      originalHeight: model.internalModel.originalHeight,
      bbox: bb,
      partCount: core.getPartCount(),
      parts: getAllParts(core),
      paramCount: core.getParameterCount(),
      params: getAllParams(core),
      drawableCount: core.getDrawableCount(),
      sampleDrawables: getAllDrawables(core).slice(0, 40),
    };
    app.stage.removeChild(model);
    model.destroy();
  }

  // Also test hiding whale/medium/adult tails and check diff pixels
  const sheet = make2d(3 * 512, 2 * 512);
  const sctx = sheet.getContext('2d');
  for (let i = 0; i < previews.length; i++) {
    const col = i % 3;
    const row = Math.floor(i / 3);
    const x0 = col * 512, y0 = row * 512;
    drawChecker(sctx, x0, y0, 512, 512, col % 2 === 0);
    sctx.drawImage(previews[i].canvas, x0, y0, 512, 512);
    sctx.fillStyle = 'rgba(0,0,0,0.72)';
    sctx.fillRect(x0 + 8, y0 + 8, 220, 34);
    sctx.fillStyle = '#fff';
    sctx.font = 'bold 20px sans-serif';
    sctx.fillText(previews[i].key + ' (' + previews[i].bb.maxX + ')', x0 + 16, y0 + 32);
  }
  await saveCanvasPng('dswhale_inspect.png', sheet);
  await saveText('inspect_meta.json', JSON.stringify(meta, null, 2));
}

async function runBake() {
  const configRes = await fetch('/bake-config.json');
  const configs = await configRes.json();

  const app = new PIXI.Application({
    width: SIZE, height: SIZE,
    backgroundAlpha: 0,
    preserveDrawingBuffer: true,
    antialias: true,
    resolution: 1,
    autoStart: false,
  });
  app.renderer.autoDensity = false;

  for (const cfg of configs) {
    await postLog('Baking form: ' + cfg.outDir);
    const model = await PIXI.live2d.Live2DModel.from(cfg.url, { autoInteract: false, autoUpdate: false });
    app.stage.removeChildren();
    app.stage.addChild(model);
    const core = model.internalModel.coreModel;
    const baseParts = savePartOpacities(core);
    const baseParams = saveParamValues(core);

    const applyBase = () => {
      restorePartOpacities(core, baseParts);
      restoreParamValues(core, baseParams);
      if (cfg.hideParts) {
        for (const pid of cfg.hideParts) setPartOpacity(core, pid, 0.0);
      }
      if (cfg.alwaysParams) {
        for (const [k, v] of Object.entries(cfg.alwaysParams)) setParam(core, k, v);
      }
    };

    const setPoseParams = (pose) => {
      applyBase();
      if (pose.params) {
        for (const [k, v] of Object.entries(pose.params)) setParam(core, k, v);
      }
      if (pose.extraHideParts) {
        for (const pid of pose.extraHideParts) setPartOpacity(core, pid, 0.0);
      }
    };

    // Frame model once on idle pose
    setPoseParams(cfg.poses.find(p => p.name === 'idle'));
    fitAndCenterModel(app, model, cfg.scaleMul || 0.85, cfg.yBias || 0);
    let initC = renderOnce(app, model, core, { physicsSteps: 8 });
    let initBb = computeBBox(initC, 12);
    if (cfg.cropYMaxFrac && initBb.opaqueCount > 100) {
      const ch = initBb.maxY - initBb.minY + 1;
      initBb.maxY = Math.min(initBb.maxY, Math.floor(initBb.minY + ch * cfg.cropYMaxFrac));
    }
    const bw = Math.max(1, initBb.maxX - initBb.minX + 1);
    const bh = Math.max(1, initBb.maxY - initBb.minY + 1);
    const frameTarget = SIZE * (cfg.frameFill || 0.78);
    const scaleFactor = Math.min(frameTarget / bw, frameTarget / bh);
    model.scale.set(model.scale.x * scaleFactor);
    const cx = (initBb.minX + initBb.maxX + 1) * 0.5;
    const cy = (initBb.minY + initBb.maxY + 1) * 0.5;
    model.position.set(model.position.x + (SIZE * 0.5 - cx) * scaleFactor,
                       model.position.y + (SIZE * 0.5 - cy) * scaleFactor);

    // Optional crop mask Y fraction (relative to idle bottom)
    const applyBottomMask = (canvas, bottomY) => {
      if (bottomY >= SIZE) return;
      const ctx = canvas.getContext('2d');
      ctx.clearRect(0, bottomY, SIZE, SIZE - bottomY);
    };

    // Render all poses at 1024 first so we share exact scale & baseline across poses
    const rendered = [];
    for (const pose of cfg.poses) {
      setPoseParams(pose);
      const physSteps = pose.physicsSteps ?? 12;
      const fullC = renderOnce(app, model, core, { physicsSteps: physSteps });
      if (cfg.cropYBottomPx) applyBottomMask(fullC, cfg.cropYBottomPx);
      const bb = computeBBox(fullC, 10);

      let tailC = null, backHairC = null, bodyC = null;
      const savedPoseParts = savePartOpacities(core);
      if (cfg.tailHideParts && cfg.tailHideParts.length > 0) {
        // Render body with tail hidden (exact ground-truth occlusion)
        for (const pid of cfg.tailHideParts) setPartOpacity(core, pid, 0.0);
        const noTailC = renderOnce(app, model, core, { physicsSteps: 0 });
        if (cfg.cropYBottomPx) applyBottomMask(noTailC, cfg.cropYBottomPx);
        const diff = diffMaskCanvas(fullC, noTailC);
        if (diff.count > 120) {
          bodyC = noTailC;
          // Render SOLO unoccluded tail using ancestor-preserving part isolation!
          restorePartOpacities(core, savedPoseParts);
          if (cfg.tailSolo && setSoloParts(core, cfg.tailHideParts)) {
            const soloC = renderOnce(app, model, core, { physicsSteps: 0 });
            if (cfg.cropYBottomPx) applyBottomMask(soloC, cfg.cropYBottomPx);
            const soloBb = computeBBox(soloC, 12);
            tailC = (soloBb.opaqueCount > 120) ? soloC : diff.canvas;
          } else {
            tailC = diff.canvas;
          }
        }
        restorePartOpacities(core, savedPoseParts);
      } else if (cfg.tailHideParams) {
        // Parametric hide (e.g. medium hide_tail: Paramcol_1 = 2)
        for (const [k, v] of Object.entries(cfg.tailHideParams)) setParam(core, k, v);
        const noTailC = renderOnce(app, model, core, { physicsSteps: 0 });
        if (cfg.cropYBottomPx) applyBottomMask(noTailC, cfg.cropYBottomPx);
        const diff = diffMaskCanvas(fullC, noTailC);
        if (diff.count > 120) {
          tailC = diff.canvas;
          bodyC = noTailC;
        }
        setPoseParams(pose);
      }

      if (cfg.backHairHideParts && cfg.backHairHideParts.length > 0) {
        const beforeBhSaved = savePartOpacities(core);
        if (cfg.tailHideParts) for (const pid of cfg.tailHideParts) setPartOpacity(core, pid, 0.0);
        if (cfg.tailHideParams) for (const [k, v] of Object.entries(cfg.tailHideParams)) setParam(core, k, v);
        const beforeBhC = renderOnce(app, model, core, { physicsSteps: 0 });
        if (cfg.cropYBottomPx) applyBottomMask(beforeBhC, cfg.cropYBottomPx);
        for (const pid of cfg.backHairHideParts) setPartOpacity(core, pid, 0.0);
        const noTailNoBhC = renderOnce(app, model, core, { physicsSteps: 0 });
        if (cfg.cropYBottomPx) applyBottomMask(noTailNoBhC, cfg.cropYBottomPx);
        const bhDiff = diffMaskCanvas(beforeBhC, noTailNoBhC);
        if (bhDiff.count > 200) {
          bodyC = noTailNoBhC;
          restorePartOpacities(core, savedPoseParts);
          if (cfg.backHairSolo && setSoloParts(core, cfg.backHairHideParts)) {
            const soloBhC = renderOnce(app, model, core, { physicsSteps: 0 });
            if (cfg.cropYBottomPx) applyBottomMask(soloBhC, cfg.cropYBottomPx);
            const soloBhBb = computeBBox(soloBhC, 12);
            backHairC = (soloBhBb.opaqueCount > 200) ? soloBhC : bhDiff.canvas;
          } else {
            backHairC = bhDiff.canvas;
          }
        }
        restorePartOpacities(core, beforeBhSaved);
      }

      rendered.push({ name: pose.name, fullC, bb, tailC, backHairC, bodyC });
    }

    // Use idle bbox height to compute uniform pixel scale -> 256px tall with 8px padding
    const idleItem = rendered.find(r => r.name === 'idle');
    const idleH = Math.max(1, idleItem.bb.maxY - idleItem.bb.minY + 1);
    const outInnerH = OUT_H - PAD * 2;
    const normScale = outInnerH / idleH;
    const unionAll = unionBBox(rendered.map(r => r.bb));
    const idleBaselineY = idleItem.bb.maxY + 1;
    const idleCenterX = (idleItem.bb.minX + idleItem.bb.maxX + 1) * 0.5;

    const anchorLines = ['[anchors]'];
    for (const item of rendered) {
      const box = item.bb;
      if (box.opaqueCount < 50) continue;
      // Compute compact per-pose width keeping baseline anchored and centered horizontally
      const wSpan = Math.max(
        Math.abs(box.maxX + 1 - idleCenterX),
        Math.abs(idleCenterX - box.minX)
      ) * 2.0;
      const outW = Math.max(128, Math.min(320, Math.ceil(wSpan * normScale) + PAD * 2));
      const outH = OUT_H;
      const dx0 = (outW * 0.5) - (idleCenterX - box.minX) * normScale;
      const dy0 = (outH - PAD) - (box.maxY + 1 - box.minY) * normScale;
      // Keep vertical alignment relative to idle feet baseline
      const footShift = (box.maxY + 1 - idleBaselineY) * normScale;
      const adjDy0 = Math.max(2, Math.min(outH - (box.maxY - box.minY + 1) * normScale - 2, dy0 + footShift * 0.15));
      const dw = (box.maxX - box.minX + 1) * normScale;
      const dh = (box.maxY - box.minY + 1) * normScale;

      const fullOut = cropScaleCanvas(item.fullC, box, outW, outH, dx0, adjDy0, dw, dh);
      await saveCanvasPng(cfg.outDir + '/' + item.name + '.png', fullOut);

      if (item.bodyC && (item.tailC || item.backHairC)) {
        const bodyOut = cropScaleCanvas(item.bodyC, box, outW, outH, dx0, adjDy0, dw, dh);
        await saveCanvasPng(cfg.outDir + '/layers/' + item.name + '_body.png', bodyOut);
        if (item.tailC) {
          const tailOut = cropScaleCanvas(item.tailC, box, outW, outH, dx0, adjDy0, dw, dh);
          await saveCanvasPng(cfg.outDir + '/layers/' + item.name + '_tail.png', tailOut);
          const a = computeRootAnchor(tailOut, bodyOut);
          anchorLines.push(item.name + '_tail_root_x = ' + a.x.toFixed(4));
          anchorLines.push(item.name + '_tail_root_y = ' + a.y.toFixed(4));
        }
        if (item.backHairC) {
          const bhOut = cropScaleCanvas(item.backHairC, box, outW, outH, dx0, adjDy0, dw, dh);
          await saveCanvasPng(cfg.outDir + '/layers/' + item.name + '_backhair.png', bhOut);
          const a = computeRootAnchor(bhOut, bodyOut);
          anchorLines.push(item.name + '_backhair_root_x = ' + a.x.toFixed(4));
          anchorLines.push(item.name + '_backhair_root_y = ' + a.y.toFixed(4));
        }
      }
      await postLog('  saved ' + cfg.outDir + '/' + item.name + '.png (' + outW + 'x' + outH +
                    ' tail=' + !!item.tailC + ' bh=' + !!item.backHairC + ')');
    }
    if (anchorLines.length > 1) {
      await saveText(cfg.outDir + '/layers/anchors.ini', anchorLines.join('\\n') + '\\n');
    }
    app.stage.removeChild(model);
    model.destroy();
  }
}

(async () => {
  try {
    if (MODE === 'inspect') await runInspect();
    else await runBake();
    await fetch('/done', { method: 'POST', body: 'ok' });
  } catch (err) {
    await postLog('ERROR: ' + (err && err.stack ? err.stack : err));
    await fetch('/done', { method: 'POST', body: 'err:' + err });
  }
})();
</script>
</body>
</html>
`;

let doneResolve;
const donePromise = new Promise((res) => { doneResolve = res; });

const bakeConfigPath = args.config ? path.resolve(args.config) : null;

const server = http.createServer((req, res) => {
  const u = new URL(req.url, 'http://127.0.0.1');
  if (u.pathname === '/bake.html') {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
    res.end(BAKE_HTML.replace('__MODE__', JSON.stringify(mode)));
    return;
  }
  if (u.pathname === '/bake-config.json' && bakeConfigPath && fs.existsSync(bakeConfigPath)) {
    res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
    fs.createReadStream(bakeConfigPath).pipe(res);
    return;
  }
  if (u.pathname === '/log' && req.method === 'POST') {
    let body = '';
    req.on('data', (c) => (body += c));
    req.on('end', () => { console.log('[PAGE]', body); res.writeHead(200); res.end('ok'); });
    return;
  }
  if (u.pathname === '/save' && req.method === 'POST') {
    const relName = (u.searchParams.get('name') || '').replace(/^[\\/]+/, '');
    if (!relName || relName.includes('..')) { res.writeHead(400); res.end('bad path'); return; }
    const chunks = [];
    req.on('data', (c) => chunks.push(c));
    req.on('end', () => {
      const text = Buffer.concat(chunks).toString('utf8');
      const idx = text.indexOf(',');
      const buf = Buffer.from(idx >= 0 ? text.slice(idx + 1) : text, 'base64');
      const dest = path.join(outDir, relName);
      fs.mkdirSync(path.dirname(dest), { recursive: true });
      fs.writeFileSync(dest, buf);
      res.writeHead(200);
      res.end('ok');
    });
    return;
  }
  if (u.pathname === '/save-text' && req.method === 'POST') {
    const relName = (u.searchParams.get('name') || '').replace(/^[\\/]+/, '');
    if (!relName || relName.includes('..')) { res.writeHead(400); res.end('bad path'); return; }
    const chunks = [];
    req.on('data', (c) => chunks.push(c));
    req.on('end', () => {
      const dest = path.join(outDir, relName);
      fs.mkdirSync(path.dirname(dest), { recursive: true });
      fs.writeFileSync(dest, Buffer.concat(chunks).toString('utf8'), 'utf8');
      res.writeHead(200);
      res.end('ok');
    });
    return;
  }
  if (u.pathname === '/done' && req.method === 'POST') {
    let body = '';
    req.on('data', (c) => (body += c));
    req.on('end', () => {
      res.writeHead(200);
      res.end('ok');
      doneResolve(body);
    });
    return;
  }

  let filePath = null;
  if (u.pathname.startsWith('/libs/')) {
    filePath = path.join(libsDir, decodeURIComponent(u.pathname.slice(6)));
  } else if (u.pathname.startsWith('/viewer/')) {
    filePath = path.join(viewerDir, decodeURIComponent(u.pathname.slice(8)));
  }
  if (!filePath || !fs.existsSync(filePath) || fs.statSync(filePath).isDirectory()) {
    res.writeHead(404);
    res.end('not found');
    return;
  }
  const ext = path.extname(filePath).toLowerCase();
  res.writeHead(200, { 'Content-Type': MIME[ext] || 'application/octet-stream' });
  fs.createReadStream(filePath).pipe(res);
});

server.listen(0, '127.0.0.1', async () => {
  const port = server.address().port;
  const userDataDir = path.join(os.tmpdir(), 'ac_edge_profile_' + port);
  fs.mkdirSync(userDataDir, { recursive: true });
  const url = `http://127.0.0.1:${port}/bake.html`;
  console.log(`Server at ${url}, launching Edge (${angleBackend})...`);

  const edgeArgs = [
    '--headless=new',
    '--disable-gpu-sandbox',
    '--no-first-run',
    '--no-default-browser-check',
    '--enable-webgl',
    '--ignore-gpu-blocklist',
    '--use-gl=angle',
    `--use-angle=${angleBackend}`,
    '--window-size=1024,1024',
    `--user-data-dir=${userDataDir}`,
    url,
  ];
  const proc = spawn(edgePath, edgeArgs, { stdio: ['ignore', 'ignore', 'pipe'] });
  proc.stderr.on('data', (d) => {
    const s = d.toString().trim();
    if (s && /error|webgl|shader|fail/i.test(s)) console.log('[EDGE]', s.slice(0, 300));
  });

  const timeout = setTimeout(() => doneResolve('err:timeout'), 180000);
  const result = await donePromise;
  clearTimeout(timeout);
  console.log('Result:', result);

  try { proc.kill(); } catch {}
  server.close();
  try { fs.rmSync(userDataDir, { recursive: true, force: true }); } catch {}
  process.exit(result === 'ok' ? 0 : 1);
});
