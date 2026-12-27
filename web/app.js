(function () {
  "use strict";

  const buildVersion = (function () {
    try {
      const s = document.currentScript;
      return s ? (new URL(s.src, window.location.href).searchParams.get("v") || "") : "";
    } catch (e) {
      return "";
    }
  })();

  const canvas = document.getElementById("canvas");
  const viewport = document.getElementById("viewport");
  const dropOverlay = document.getElementById("drop-overlay");
  const runtimeStatus = document.getElementById("runtime-status");
  const romPicker = document.getElementById("rom-picker");
  const romPickerBtn = document.getElementById("rom-picker-btn");
  const romPickerText = document.getElementById("rom-picker-text");
  const romPickerMenu = document.getElementById("rom-picker-menu");
  const romPickerThumb = document.createElement("img");
  romPickerThumb.id = "rom-picker-thumb";
  romPickerThumb.className = "rom-thumb";
  romPickerThumb.width = 48;
  romPickerThumb.height = 36;
  romPickerThumb.alt = "";
  romPickerThumb.hidden = true;
  romPickerBtn.insertBefore(romPickerThumb, romPickerText);
  const romFileInput = document.getElementById("rom-file");
  const btnStart = document.getElementById("btn-start");
  const btnReset = document.getElementById("btn-reset");
  const btnPause = document.getElementById("btn-pause");
  const btnAudio = document.getElementById("btn-audio");
  const volumeSlider = document.getElementById("volume-slider");
  const volumeValue = document.getElementById("volume-value");
  const btnSaveState = document.getElementById("btn-save-state");
  const stateFileInput = document.getElementById("state-file");
  const lblLoadState = document.getElementById("lbl-load-state");
  const btnFullscreen = document.getElementById("btn-fullscreen");
  const statusRom = document.getElementById("status-rom");
  const statusState = document.getElementById("status-state");
  const statusGamepad = document.getElementById("status-gamepad");

  const DEFAULT_ROM_PATH = "roms/original/planetd.rom";

  let api = null;
  let audioEnabled = false;
  let paused = false;
  let activeRomName = "";
  let optionButtons = [];
  let selectedOptionIndex = -1;
  let startKeyTimer = null;

  function setRuntimeStatus(text) {
    runtimeStatus.textContent = text;
  }

  function setStateLabel(text) {
    statusState.textContent = text;
  }

  function setControlsEnabled(enabled) {
    romPickerBtn.disabled = !enabled;
    btnStart.disabled = !enabled;
    btnReset.disabled = !enabled;
    btnPause.disabled = !enabled;
    btnAudio.disabled = !enabled;
    volumeSlider.disabled = !enabled;
    btnSaveState.disabled = !enabled;
    stateFileInput.disabled = !enabled;
    if (enabled) {
      lblLoadState.classList.remove("btn-disabled");
    } else {
      lblLoadState.classList.add("btn-disabled");
      closeRomMenu();
    }
  }

  function isRomMenuOpen() {
    return !romPickerMenu.hidden;
  }

  function openRomMenu() {
    if (romPickerBtn.disabled || optionButtons.length === 0) {
      return;
    }
    romPickerMenu.hidden = false;
    romPickerBtn.setAttribute("aria-expanded", "true");
    const targetIdx = selectedOptionIndex >= 0 ? selectedOptionIndex : 0;
    const target = optionButtons[targetIdx];
    if (target) {
      target.focus();
      target.scrollIntoView({ block: "nearest" });
    }
  }

  function closeRomMenu() {
    if (!romPickerMenu.hidden) {
      romPickerMenu.hidden = true;
      romPickerBtn.setAttribute("aria-expanded", "false");
    }
  }

  function updatePickerSelection(index, label, preview) {
    for (let i = 0; i < optionButtons.length; i++) {
      const active = i === index;
      optionButtons[i].classList.toggle("is-selected", active);
      optionButtons[i].setAttribute("aria-selected", active ? "true" : "false");
    }
    selectedOptionIndex = index;
    romPickerText.textContent = label || "Select ROM";
    if (preview) {
      romPickerThumb.src = preview;
      romPickerThumb.hidden = false;
    } else {
      romPickerThumb.removeAttribute("src");
      romPickerThumb.hidden = true;
    }
  }

  function unlockAudio() {
    const sdl2 = window.Module && window.Module.SDL2;
    if (sdl2 && sdl2.audioContext && sdl2.audioContext.state === "suspended") {
      sdl2.audioContext.resume().catch(function () {});
    }
  }

  function focusCanvas() {
    canvas.focus({ preventScroll: true });
  }

  function syncPauseUi() {
    btnPause.textContent = paused ? "Resume (F2)" : "Pause (F2)";
    if (activeRomName) {
      setStateLabel(paused ? "Paused" : "Running");
    }
  }

  function sanitizeSaveName(name) {
    const base = (name || "creativemu2").replace(/\.[^.]+$/, "");
    return base.replace(/[^a-zA-Z0-9_-]/g, "_") + ".sav";
  }

  function loadRomBytes(bytes, displayName) {
    if (!api || !window.Module || !window.Module.FS) {
      return;
    }

    const fs = window.Module.FS;
    try {
      fs.mkdir("/tmp");
    } catch (e) {
      // Directory already exists.
    }

    const targetPath = "/tmp/cart.rom";
    fs.writeFile(targetPath, bytes);

    const ok = api.loadRom(targetPath);
    if (ok) {
      activeRomName = displayName || "cart.rom";
      statusRom.textContent = activeRomName;
      paused = false;
      syncPauseUi();
      setRuntimeStatus("Ready");
      api.setAudio(audioEnabled ? 1 : 0);
      unlockAudio();
      focusCanvas();
    } else {
      setRuntimeStatus("Failed to load ROM: " + (displayName || "cart.rom"));
      setStateLabel("ROM load error");
    }
  }

  async function loadRomFromUrl(url, displayName) {
    setRuntimeStatus("Loading " + displayName + "...");
    try {
      const resp = await fetch(url);
      if (!resp.ok) {
        throw new Error("HTTP " + resp.status);
      }
      const buf = await resp.arrayBuffer();
      loadRomBytes(new Uint8Array(buf), displayName);
    } catch (err) {
      setRuntimeStatus("Error fetching ROM: " + err.message);
      setStateLabel("ROM load error");
    }
  }

  async function loadRomList() {
    try {
      const romsUrl = buildVersion ? ("roms.json?v=" + encodeURIComponent(buildVersion)) : "roms.json";
      const resp = await fetch(romsUrl);
      if (!resp.ok) {
        throw new Error("HTTP " + resp.status);
      }
      const entries = await resp.json();
      romPickerMenu.innerHTML = "";
      optionButtons = [];
      selectedOptionIndex = -1;

      const groups = new Map();
      for (const entry of entries) {
        const gName = entry.group || "Other";
        if (!groups.has(gName)) {
          groups.set(gName, []);
        }
        groups.get(gName).push(entry);
      }

      let defaultIndex = -1;
      let defaultEntry = null;
      for (const [groupName, items] of groups.entries()) {
        const header = document.createElement("div");
        header.className = "rom-group-header";
        header.setAttribute("role", "presentation");
        header.textContent = groupName;
        romPickerMenu.appendChild(header);

        for (const item of items) {
          const idx = optionButtons.length;
          const btn = document.createElement("button");
          btn.type = "button";
          btn.className = "rom-option";
          btn.setAttribute("role", "option");
          btn.setAttribute("aria-selected", "false");
          btn.dataset.index = String(idx);
          btn.dataset.path = item.path;
          btn.dataset.name = item.name;
          if (item.preview) {
            btn.dataset.preview = item.preview;
            const img = document.createElement("img");
            img.className = "rom-option-thumb";
            img.width = 64;
            img.height = 48;
            img.loading = "lazy";
            img.alt = "";
            img.src = item.preview;
            btn.appendChild(img);
          }
          const span = document.createElement("span");
          span.className = "rom-option-name";
          span.textContent = item.name;
          btn.appendChild(span);

          btn.addEventListener("click", function () {
            updatePickerSelection(idx, item.name, item.preview || "");
            closeRomMenu();
            loadRomFromUrl(item.path, item.name);
          });

          romPickerMenu.appendChild(btn);
          optionButtons.push(btn);

          if (item.path === DEFAULT_ROM_PATH) {
            defaultIndex = idx;
            defaultEntry = item;
          }
        }
      }

      if (!defaultEntry && optionButtons.length > 0) {
        defaultIndex = 0;
        const firstBtn = optionButtons[0];
        defaultEntry = {
          path: firstBtn.dataset.path,
          name: firstBtn.dataset.name,
          preview: firstBtn.dataset.preview || ""
        };
      }

      if (defaultEntry) {
        updatePickerSelection(defaultIndex, defaultEntry.name, defaultEntry.preview || "");
        await loadRomFromUrl(defaultEntry.path, defaultEntry.name);
      } else {
        romPickerText.textContent = "No ROMs available";
        setStateLabel("Waiting for ROM");
      }
    } catch (err) {
      romPickerMenu.innerHTML = "";
      optionButtons = [];
      selectedOptionIndex = -1;
      romPickerText.textContent = "No ROM list available";
      setRuntimeStatus("ROM list unavailable (" + err.message + ")");
      setStateLabel("Waiting for ROM");
    }
  }

  function updateGamepadStatus() {
    if (!navigator.getGamepads) {
      return;
    }
    const pads = Array.from(navigator.getGamepads()).filter(Boolean);
    if (pads.length === 0) {
      statusGamepad.textContent = "None connected";
    } else {
      statusGamepad.textContent = pads.map(function (p) { return p.id; }).join(" | ");
    }
  }

  romPickerBtn.addEventListener("click", function () {
    if (isRomMenuOpen()) {
      closeRomMenu();
      focusCanvas();
    } else {
      openRomMenu();
    }
  });

  romPickerMenu.addEventListener("keydown", function (ev) {
    if (!isRomMenuOpen()) {
      return;
    }
    const activeIdx = optionButtons.indexOf(document.activeElement);
    if (ev.key === "ArrowDown") {
      ev.preventDefault();
      const nextIdx = activeIdx < optionButtons.length - 1 ? activeIdx + 1 : 0;
      optionButtons[nextIdx].focus();
      optionButtons[nextIdx].scrollIntoView({ block: "nearest" });
    } else if (ev.key === "ArrowUp") {
      ev.preventDefault();
      const prevIdx = activeIdx > 0 ? activeIdx - 1 : optionButtons.length - 1;
      optionButtons[prevIdx].focus();
      optionButtons[prevIdx].scrollIntoView({ block: "nearest" });
    } else if (ev.key === "Escape") {
      ev.preventDefault();
      closeRomMenu();
      focusCanvas();
    }
  });

  document.addEventListener("click", function (ev) {
    if (isRomMenuOpen() && !romPicker.contains(ev.target)) {
      closeRomMenu();
    }
  });

  romFileInput.addEventListener("change", async function () {
    const file = romFileInput.files && romFileInput.files[0];
    if (!file) {
      return;
    }
    closeRomMenu();
    updatePickerSelection(-1, file.name, "");
    const buf = await file.arrayBuffer();
    loadRomBytes(new Uint8Array(buf), file.name);
    romFileInput.value = "";
  });

  btnStart.addEventListener("click", function () {
    if (!api) {
      return;
    }
    unlockAudio();
    if (startKeyTimer !== null) {
      clearTimeout(startKeyTimer);
    }
    api.key(118, 1); // SDLK_v
    startKeyTimer = setTimeout(function () {
      startKeyTimer = null;
      if (api) {
        api.key(118, 0);
      }
    }, 100);
    focusCanvas();
  });

  btnReset.addEventListener("click", function () {
    if (!api) {
      return;
    }
    unlockAudio();
    api.reset();
    focusCanvas();
  });

  btnPause.addEventListener("click", function () {
    if (!api) {
      return;
    }
    unlockAudio();
    paused = !paused;
    api.setPaused(paused ? 1 : 0);
    syncPauseUi();
    focusCanvas();
  });

  btnAudio.addEventListener("click", function () {
    if (!api) {
      return;
    }
    audioEnabled = !audioEnabled;
    btnAudio.textContent = audioEnabled ? "Audio: On" : "Audio: Off";
    api.setAudio(audioEnabled ? 1 : 0);
    if (audioEnabled) {
      unlockAudio();
    }
    focusCanvas();
  });

  volumeSlider.addEventListener("input", function () {
    const val = parseInt(volumeSlider.value, 10);
    volumeValue.textContent = val + "%";
    if (api) {
      api.setVolume(val);
    }
  });

  volumeSlider.addEventListener("change", function () {
    focusCanvas();
  });

  btnSaveState.addEventListener("click", function () {
    if (!api || !window.Module || !window.Module.FS) {
      return;
    }
    const ok = api.saveState();
    if (!ok) {
      setRuntimeStatus("Load a ROM before saving state");
      return;
    }
    try {
      const data = window.Module.FS.readFile("/state.sav");
      const blob = new Blob([data], { type: "application/octet-stream" });
      const url = URL.createObjectURL(blob);
      const a = document.createElement("a");
      a.href = url;
      a.download = sanitizeSaveName(activeRomName);
      document.body.appendChild(a);
      a.click();
      document.body.removeChild(a);
      URL.revokeObjectURL(url);
      setRuntimeStatus("State saved: " + a.download);
    } catch (err) {
      setRuntimeStatus("Failed to read state.sav: " + err.message);
    }
    focusCanvas();
  });

  stateFileInput.addEventListener("change", async function () {
    if (!api || !window.Module || !window.Module.FS) {
      return;
    }
    const file = stateFileInput.files && stateFileInput.files[0];
    if (!file) {
      return;
    }
    try {
      const buf = await file.arrayBuffer();
      window.Module.FS.writeFile("/state.sav", new Uint8Array(buf));
      const ok = api.loadState();
      if (ok) {
        setRuntimeStatus("State loaded: " + file.name);
      } else {
        setRuntimeStatus("Load a ROM before loading state");
      }
    } catch (err) {
      setRuntimeStatus("Failed to load state: " + err.message);
    }
    stateFileInput.value = "";
    focusCanvas();
  });

  btnFullscreen.addEventListener("click", function () {
    if (!document.fullscreenElement) {
      canvas.requestFullscreen().catch(function () {});
    } else {
      document.exitFullscreen().catch(function () {});
    }
    focusCanvas();
  });

  canvas.addEventListener("pointerdown", function () {
    unlockAudio();
    focusCanvas();
  });

  window.addEventListener("keydown", function (ev) {
    unlockAudio();
    if (document.activeElement === canvas) {
      if (
        ev.code === "ArrowUp" ||
        ev.code === "ArrowDown" ||
        ev.code === "ArrowLeft" ||
        ev.code === "ArrowRight" ||
        ev.code === "Space" ||
        ev.code === "F2" ||
        ev.code === "F5"
      ) {
        ev.preventDefault();
      }
      if (ev.code === "F2" && api) {
        setTimeout(function () {
          paused = api.isPaused() !== 0;
          syncPauseUi();
        }, 0);
      }
    }
  });

  viewport.addEventListener("dragover", function (ev) {
    ev.preventDefault();
    viewport.classList.add("drag-over");
    dropOverlay.hidden = false;
  });

  viewport.addEventListener("dragleave", function (ev) {
    if (ev.target === viewport || !viewport.contains(ev.relatedTarget)) {
      viewport.classList.remove("drag-over");
      dropOverlay.hidden = true;
    }
  });

  viewport.addEventListener("drop", async function (ev) {
    ev.preventDefault();
    viewport.classList.remove("drag-over");
    dropOverlay.hidden = true;
    const file = ev.dataTransfer && ev.dataTransfer.files && ev.dataTransfer.files[0];
    if (!file) {
      return;
    }
    closeRomMenu();
    updatePickerSelection(-1, file.name, "");
    const buf = await file.arrayBuffer();
    loadRomBytes(new Uint8Array(buf), file.name);
  });

  window.addEventListener("gamepadconnected", updateGamepadStatus);
  window.addEventListener("gamepaddisconnected", updateGamepadStatus);

  window.Module = {
    canvas: canvas,
    locateFile: function (path, prefix) {
      const base = (prefix || "") + path;
      return buildVersion ? (base + "?v=" + encodeURIComponent(buildVersion)) : base;
    },
    print: function (text) {
      console.log("[CreatiVemu2]", text);
    },
    printErr: function (text) {
      console.error("[CreatiVemu2]", text);
    },
    onRuntimeInitialized: function () {
      api = {
        loadRom: window.Module.cwrap("cv_web_load_rom", "number", ["string"]),
        reset: window.Module.cwrap("cv_web_reset", null, []),
        setPaused: window.Module.cwrap("cv_web_set_paused", null, ["number"]),
        isPaused: window.Module.cwrap("cv_web_is_paused", "number", []),
        setAudio: window.Module.cwrap("cv_web_set_audio", null, ["number"]),
        setVolume: window.Module.cwrap("cv_web_set_volume", null, ["number"]),
        saveState: window.Module.cwrap("cv_web_save_state", "number", []),
        loadState: window.Module.cwrap("cv_web_load_state", "number", []),
        key: window.Module.cwrap("cv_web_key", null, ["number", "number"])
      };
      api.setAudio(0);
      api.setVolume(parseInt(volumeSlider.value, 10));
      setControlsEnabled(true);
      setRuntimeStatus("Runtime ready");
      updateGamepadStatus();
      loadRomList();
    }
  };
})();
