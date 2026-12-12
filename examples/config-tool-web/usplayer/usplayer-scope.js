/*
 * USBSID-Player: a cycle exact C64 SID player for USBSID-Pico,
 * command line playback, websites and for embedding on RP2040/RP2350.
 *
 * usplayer-scope.js
 * Oscilloscope boxes for software audio, one canvas per trace (see usplayer-softaudio.js)
 *
 * VoiceScope draws one trace
 * ScopeMosaic lays out the boxes, 3 rows for one chip, a column per chip for more
 * Output traces get full width rows below
 *
 * This file is part of USBSID-Player (https://github.com/LouDnl/USBSID-Player)
 * File author: LouD
 *
 * Copyright (c) 2026 LouD
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/* Max chips in a mosaic */
const MAX_CHIPS = 4;

/*
 * Oscilloscope of one voice on a canvas
 * Data runs 1/45 s longer than shown, sync mode starts at the last rising
 * midline crossing in that part to hold a periodic wave in place
 */
export class VoiceScope {
  /**
   * @param {HTMLCanvasElement} canvas  where to draw
   * @param {object} source    scopeData(voice, out) and scopeRate(), the adapter
   * @param {number|string} voice  0-based, chip 1 voices 1-3 first, or output trace id
   */
  constructor(canvas, source, voice) {
    this.canvas = canvas;
    this.ctx = canvas.getContext('2d');
    this.source = source;
    this.voice = voice;
    this.syncMode = true;
    this.zoom = 3;
    this.color = '#7c70da';
    this.label = '';          /* text in corner, output traces only */
    this.data = new Float32Array(0);
  }

  /**
   * Set the time shown, (zoom + 1) / 60 s
   *
   * @param {number} zoom 1 (closest) to 5 (farthest)
   */
  setZoom(zoom) { this.zoom = Math.min(5, Math.max(1, zoom | 0)); }

  /* Size the drawing buffer to the canvas size on screen */
  fit() {
    const r = window.devicePixelRatio || 1;
    const w = Math.max(1, Math.round(this.canvas.clientWidth * r));
    const h = Math.max(1, Math.round(this.canvas.clientHeight * r));
    if (this.canvas.width !== w) this.canvas.width = w;
    if (this.canvas.height !== h) this.canvas.height = h;
  }

  /* Draw the latest output of the voice */
  draw() {
    const rate = this.source.scopeRate();
    const scan = Math.floor(rate / 45);
    const total = Math.min(16384, Math.floor(rate / 60 * (this.zoom + 1)));
    if (total <= scan) return;
    if (this.data.length !== total) this.data = new Float32Array(total);
    if (!this.source.scopeData(this.voice, this.data)) {
      if (this.label) this.idle();
      return;
    }

    const data = this.data, shown = total - scan;
    let start = scan, min = data[scan], max = data[scan];
    for (let i = scan + 1; i < total; i++) {
      if (data[i] < min) min = data[i];
      if (data[i] > max) max = data[i];
    }
    const mid = (min + max) / 2;
    if (this.syncMode && max - min > 0.01) {
      for (let i = scan; i > 0; i--) {
        if (data[i - 1] < mid && data[i] >= mid) { start = i; break; }
      }
    }

    /* Full swing is about 1, drawn at 90% of the height */
    /* Output traces can swing up to 2, shrink to fit box */
    const w = this.canvas.width, h = this.canvas.height;
    const scale = h * 0.9 / (this.label ? Math.max(1, max - min) : 1);
    const step = w / shown, center = h / 2;
    const ctx = this.ctx;
    ctx.clearRect(0, 0, w, h);
    ctx.strokeStyle = this.color;
    ctx.lineWidth = Math.max(1, Math.round(window.devicePixelRatio || 1));
    ctx.beginPath();
    for (let i = 0; i < shown; i++) {
      const y = center - (data[start + i] - mid) * scale;
      if (i === 0) ctx.moveTo(0, y);
      else ctx.lineTo(i * step, y);
    }
    ctx.stroke();
    this._drawLabel();
  }

  /* Name output trace in top left corner */
  _drawLabel() {
    if (!this.label) return;
    const r = window.devicePixelRatio || 1;
    this.ctx.font = Math.round(10 * r) + 'px monospace';
    this.ctx.textBaseline = 'top';
    this.ctx.fillStyle = this.color;
    this.ctx.fillText(this.label, 4 * r, 3 * r);
  }

  /* Draw a faded midline for a stopped or paused tune */
  idle() {
    const w = this.canvas.width, h = this.canvas.height;
    const ctx = this.ctx;
    ctx.clearRect(0, 0, w, h);
    ctx.strokeStyle = this.color;
    ctx.globalAlpha = 0.4;
    ctx.beginPath();
    ctx.moveTo(0, h / 2);
    ctx.lineTo(w, h / 2);
    ctx.stroke();
    ctx.globalAlpha = 1;
    this._drawLabel();
  }
}

/*
 * Oscilloscope boxes of a tune in a container element
 * Builds canvas.usp-scope elements in a div.usp-scope-mosaic grid, --usp-scope-cols = column count
 */
export class ScopeMosaic {
  /**
   * @param {HTMLElement} container  emptied and filled with the boxes
   * @param {object} source          the adapter, see VoiceScope
   *                                  optional scopeOutputs() adds output boxes
   * @param {object} [opts]          { onVoiceClick(chip, voice) }, both from 1
   */
  constructor(container, source, opts = {}) {
    this.container = container;
    this.source = source;
    this.onVoiceClick = opts.onVoiceClick || null;
    this.chips = 0;
    this.scopes = [];
    this._layoutKey = '';
    this.zoom = 3;
    this.syncMode = true;
    this.color = '#7c70da';
    this._raf = 0;
    this._playing = () => true;
  }

  /**
   * Lay out the boxes for a chip count if it changed
   * Rebuild on changed output traces too
   *
   * @param {number} chips 1 to 4
   */
  layout(chips) {
    chips = Math.min(MAX_CHIPS, Math.max(1, chips | 0));
    const outputs = typeof this.source.scopeOutputs === 'function'
      ? this.source.scopeOutputs() : [];
    const key = chips + ':' + outputs.map((o) => o.label).join();
    if (key === this._layoutKey) return;
    this._layoutKey = key;
    this.chips = chips;
    this.scopes = [];
    this.container.textContent = '';
    const grid = document.createElement('div');
    grid.className = 'usp-scope-mosaic';
    grid.style.setProperty('--usp-scope-cols', String(chips));
    /* Row by row, voice 1 of all chips, then voice 2, then voice 3 */
    for (let voice = 1; voice <= 3; voice++) {
      for (let chip = 1; chip <= chips; chip++) {
        const canvas = document.createElement('canvas');
        canvas.className = 'usp-scope';
        canvas.dataset.chip = String(chip);
        canvas.dataset.voice = String(voice);
        canvas.title = (chips > 1 ? 'SID ' + chip + ' ' : '') + 'voice ' + voice +
                       ' (click to mute)';
        if (this.onVoiceClick) {
          canvas.addEventListener('click', () => this.onVoiceClick(chip, voice));
        }
        grid.appendChild(canvas);
        this._addScope(canvas, (chip - 1) * 3 + voice - 1);
      }
    }
    /* Output traces: no mute */
    for (const out of outputs) {
      const canvas = document.createElement('canvas');
      canvas.className = 'usp-scope usp-scope-output';
      canvas.title = out.label;
      grid.appendChild(canvas);
      this._addScope(canvas, out.id).label = out.label;
    }
    this.container.appendChild(grid);
  }

  /* Build scope of one box with current settings */
  _addScope(canvas, id) {
    const scope = new VoiceScope(canvas, this.source, id);
    scope.setZoom(this.zoom);
    scope.syncMode = this.syncMode;
    scope.color = this.color;
    this.scopes.push(scope);
    return scope;
  }

  /** @param {number} zoom 1 (closest) to 5 (farthest) */
  setZoom(zoom) {
    this.zoom = zoom;
    for (const s of this.scopes) s.setZoom(zoom);
  }

  /** @param {boolean} on hold periodic waves in place */
  setSyncMode(on) {
    this.syncMode = !!on;
    for (const s of this.scopes) s.syncMode = this.syncMode;
  }

  /** @param {string} color CSS color of the traces */
  setColor(color) {
    this.color = color;
    for (const s of this.scopes) s.color = color;
  }

  /**
   * Dim the boxes of muted voices.
   *
   * @param {function(number): number} maskOf  chip (from 1) to mute bits,
   *                                           bit 0 = voice 1
   */
  showMutes(maskOf) {
    for (const s of this.scopes) {
      if (s.label) continue;
      const chip = Number(s.canvas.dataset.chip), voice = Number(s.canvas.dataset.voice);
      const muted = (maskOf(chip) & (1 << (voice - 1))) !== 0;
      s.canvas.classList.toggle('usp-scope-muted', muted);
    }
  }

  /**
   * Draw every animation frame until stop()
   *
   * @param {function(): boolean} playing  false draws idle midlines
   */
  start(playing) {
    if (playing) this._playing = playing;
    if (this._raf) return;
    const frame = () => {
      this._raf = requestAnimationFrame(frame);
      const live = this._playing();
      for (const s of this.scopes) {
        s.fit();
        if (live) s.draw();
        else s.idle();
      }
    };
    this._raf = requestAnimationFrame(frame);
  }

  /* Stop drawing */
  stop() {
    if (this._raf) cancelAnimationFrame(this._raf);
    this._raf = 0;
  }
}
