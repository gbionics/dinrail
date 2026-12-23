"use strict";

// Web viewer of dr_multipleimages_web_viewer. The images are received from LiveKit (WebRTC). The
// browser asks the images, size and rate that it wants to the device with its RPC, and it
// subscribes only to the tracks that the device publishes for it.

const CONFIGURE_METHOD = "dinrail.multipleimages.configure";
const PROTOCOL_VERSION = 8;
const POLL_PERIOD_MS = 1000;
const RECONNECT_PERIOD_MS = 3000;

const elements = {
  cameras: document.getElementById("cameras"),
  camerasOff: document.getElementById("cameras-off"),
  status: document.getElementById("status"),
  message: document.getElementById("message"),
  fps: document.getElementById("fps"),
  width: document.getElementById("width"),
  zoom: document.getElementById("zoom"),
};

const cameras = new Map(); // image name -> camera card
let session = null;
let room = null;
let sourceAttached = false;
let maxFps = 30;
let lastRequestKey = null;
let requestGeneration = 0;
let requestBusy = false;
let requestPending = false;
let controlsInitialized = false;

function setStatus(text, kind) {
  elements.status.textContent = text;
  elements.status.className = "status" + (kind ? " " + kind : "");
}

function setMessage(text) {
  elements.message.textContent = text || "";
}

// Options of the URL: ?images=rgb,depth&fps=10&width=640&depth_min=300&depth_max=3000
const urlParams = new URLSearchParams(window.location.search);
const urlImages = urlParams.has("images")
  ? new Set(urlParams.get("images").split(",").filter(Boolean))
  : null;

function initializeControl(select, values, defaultValue, urlKey, isValid, label) {
  const override = urlParams.get(urlKey);
  const numericOverride = override?.trim() ? Number(override) : NaN;
  const selected = isValid(numericOverride) ? numericOverride : defaultValue;
  select.replaceChildren();
  for (const value of new Set([...values, selected])) {
    const option = document.createElement("option");
    option.value = String(value);
    option.textContent = label(value);
    select.add(option);
  }
  select.value = String(selected);
  select.disabled = false;
}

function initializeControls(data) {
  initializeControl(
    elements.fps, data.fps_options, data.default_fps, "fps",
    (value) => Number.isFinite(value) && value > 0,
    (value) => value + " fps"
  );
  initializeControl(
    elements.width, data.width_options, data.default_width, "width",
    (value) => Number.isInteger(value) && value >= 0 && value <= 2147483647,
    (value) => value === 0 ? "Native" : value + " px"
  );
}

const VIEW_ASPECT_RATIO = 4 / 3;
const MIN_CARD_WIDTH = 240;
let layoutColumns = 0;
let layoutViewHeight = 0;

// Choose the number of columns that shows the images as large as possible in the window
function updateLayout() {
  const container = elements.cameras;
  const first = container.firstElementChild;
  if (!first) return;
  const count = container.children.length;
  const gap = parseFloat(getComputedStyle(container).rowGap) || 0;
  const cardStyle = getComputedStyle(first);
  const padding = parseFloat(cardStyle.paddingLeft) + parseFloat(cardStyle.paddingRight);
  const view = first.querySelector(".view");
  const chrome = first.offsetHeight - view.offsetHeight;
  const width = container.clientWidth;
  const top = container.getBoundingClientRect().top + window.scrollY;
  const bodyMargin = parseFloat(getComputedStyle(document.body).marginBottom) || 0;
  const height = window.innerHeight - top - bodyMargin;

  let bestColumns = 1;
  let bestViewHeight = -Infinity;
  for (let columns = 1; columns <= count; ++columns) {
    const cardWidth = (width - (columns - 1) * gap) / columns;
    if (columns > 1 && cardWidth < MIN_CARD_WIDTH) break;
    const rows = Math.ceil(count / columns);
    const viewHeight = Math.min(
      (cardWidth - padding) / VIEW_ASPECT_RATIO,
      (height - (rows - 1) * gap) / rows - chrome
    );
    if (viewHeight > bestViewHeight) {
      bestColumns = columns;
      bestViewHeight = viewHeight;
    }
  }

  // When the window is too small, the page scrolls instead of making the images tiny
  const viewHeight = Math.round(Math.max(bestViewHeight, 180));
  if (bestColumns !== layoutColumns) {
    layoutColumns = bestColumns;
    container.style.gridTemplateColumns = "repeat(" + bestColumns + ", minmax(0, 1fr))";
  }
  if (viewHeight !== layoutViewHeight) {
    layoutViewHeight = viewHeight;
    container.style.setProperty("--view-max-height", viewHeight + "px");
  }
}

// The images that are off are collapsed in a strip above the grid, so they do not take a cell of
// it. Each container keeps the cards in the order of the images.
function placeCamera(camera) {
  const on = camera.checkbox.checked;
  const container = on ? elements.cameras : elements.camerasOff;
  camera.section.classList.toggle("off", !on);
  if (camera.section.parentElement === container) return;
  let next = null;
  let found = false;
  for (const other of cameras.values()) {
    if (other === camera) {
      found = true;
    } else if (found && other.section.parentElement === container) {
      next = other.section;
      break;
    }
  }
  container.insertBefore(camera.section, next);
}

function urlNumber(name, fallback) {
  const value = Number(urlParams.get(name));
  return urlParams.has(name) && Number.isFinite(value) ? value : fallback;
}

function createCamera(name) {
  const section = document.createElement("section");
  section.className = "camera";

  const header = document.createElement("header");
  const title = document.createElement("h2");
  const checkbox = document.createElement("input");
  checkbox.type = "checkbox";
  checkbox.checked = urlImages === null || urlImages.has(name);
  const label = document.createElement("span");
  label.textContent = name;
  const state = document.createElement("span");
  const format = document.createElement("span");
  format.className = "badge";
  title.append(checkbox, label, state, format);
  header.append(title);

  const view = document.createElement("div");
  view.className = "view";
  const placeholder = document.createElement("span");
  placeholder.className = "placeholder";
  view.append(placeholder);

  const info = document.createElement("div");
  info.className = "info";
  const stamp = document.createElement("span");
  const rate = document.createElement("span");
  info.append(stamp, rate);

  section.append(header, view, info);

  const camera = {
    name,
    section,
    checkbox,
    state,
    format,
    view,
    placeholder,
    stamp,
    rate,
    track: null,
    description: null,
    playback: null,
  };
  checkbox.addEventListener("change", () => {
    showPlaceholder(
      camera,
      !checkbox.checked
        ? "Off"
        : camera.description?.state === "missing"
          ? "Not available"
          : "Waiting for the images..."
    );
    showState(camera);
    placeCamera(camera);
    updateLayout();
    syncStream();
  });
  cameras.set(name, camera);
  placeCamera(camera);
  return camera;
}

function showPlaceholder(camera, text) {
  camera.track = null;
  camera.playback = null;
  camera.rate.textContent = "";
  camera.placeholder.textContent = text;
  camera.view.replaceChildren(camera.placeholder);
}

// The state is the one of the camera, it only means something for the images that this page receives
function showState(camera) {
  const description = camera.description;
  if (!description) return;
  const off = !camera.checkbox.checked;
  const state = off ? "off" : description.state;
  camera.state.className = "badge " + state;
  camera.state.textContent = state.replace("_", " ");
  camera.stamp.textContent = off ? "" : "stamp " + (description.stamp_ns / 1e9).toFixed(3) + " s";
}

function updateCamera(camera, description) {
  const previous = camera.description;
  camera.description = description;
  showState(camera);
  camera.format.textContent = description.format + " " + description.width + "x" + description.height;
  if (!camera.track && (previous === null || previous.state !== description.state)) {
    showPlaceholder(
      camera,
      !camera.checkbox.checked
        ? "Off"
        : description.state === "missing"
          ? "Not available"
          : "Waiting for the images..."
    );
  }
}

async function poll() {
  try {
    const response = await fetch("/api/images", { cache: "no-store" });
    if (!response.ok) throw new Error("HTTP " + response.status);
    const data = await response.json();
    maxFps = data.max_fps || maxFps;
    if (!controlsInitialized) {
      initializeControls(data);
      controlsInitialized = true;
    }
    const names = new Set(data.images.map((image) => image.name));
    for (const [name, camera] of cameras) {
      if (names.has(name)) continue;
      if (camera.track) camera.track.detach(camera.playback.video);
      camera.section.remove();
      cameras.delete(name);
    }
    for (const image of data.images) {
      updateCamera(cameras.get(image.name) || createCamera(image.name), image);
    }
    sourceAttached = data.attached;
    if (!sourceAttached) {
      invalidateStreamRequest();
      setMessage("No camera is attached to the viewer.");
    } else if (data.images.length === 0) {
      setMessage("The camera has no images.");
    } else if (elements.message.textContent.startsWith("No camera")) {
      setMessage("");
    }
    updateLayout();
    syncStream();
  } catch (error) {
    setMessage("Cannot reach the viewer: " + error.message);
  } finally {
    setTimeout(poll, POLL_PERIOD_MS);
  }
}

// The request that describes the images that the browser wants to receive
function buildRequest() {
  const fps = Math.min(Number(elements.fps.value), maxFps);
  const maxWidth = Number(elements.width.value);
  const depthMin = urlNumber("depth_min", session.depth_min);
  const depthMax = urlNumber("depth_max", session.depth_max);
  const images = [];
  for (const camera of cameras.values()) {
    const description = camera.description;
    if (!camera.checkbox.checked || !description || description.state === "missing") continue;
    const image = { name: camera.name, width: 0, height: 0 };
    if (maxWidth > 0 && description.width > maxWidth) {
      image.width = maxWidth;
      image.height = Math.max(1, Math.round((maxWidth * description.height) / description.width));
    }
    if (description.format === "depth16") {
      image.render = "colormap";
      image.range_min = depthMin;
      image.range_max = depthMax;
    }
    images.push(image);
  }
  return { version: PROTOCOL_VERSION, fps, images };
}

function invalidateStreamRequest() {
  lastRequestKey = null;
  ++requestGeneration;
}

async function syncStream() {
  if (!sourceAttached || !room || !session || room.state !== "connected") return;
  if (requestBusy) {
    requestPending = true;
    return;
  }
  const request = buildRequest();
  const key = JSON.stringify(request);
  if (key === lastRequestKey) return;
  if (lastRequestKey === null && request.images.length === 0) {
    lastRequestKey = key;
    return;
  }
  const generation = requestGeneration;
  requestBusy = true;
  try {
    const payload = await room.localParticipant.performRpc({
      destinationIdentity: session.server_identity,
      method: CONFIGURE_METHOD,
      payload: key,
      responseTimeout: 10000,
    });
    if (generation !== requestGeneration) return;
    const reply = JSON.parse(payload);
    if (reply.status === 0) {
      lastRequestKey = key;
      setMessage("");
      subscribeToMyTracks();
    } else {
      lastRequestKey = null;
      setMessage("The robot rejected the request: " + (reply.message || "error " + reply.status));
    }
  } catch (error) {
    if (generation !== requestGeneration) return;
    lastRequestKey = null;
    setMessage("Cannot configure the images: " + (error.message || error));
  } finally {
    requestBusy = false;
    if (requestPending) {
      requestPending = false;
      syncStream();
    }
  }
}

// The tracks of this browser are named "<identity of the browser>/<name of the image>"
function imageNameOf(publication) {
  const prefix = session.identity + "/";
  return publication.trackName.startsWith(prefix) ? publication.trackName.slice(prefix.length) : null;
}

function subscribeIfMine(publication, participant) {
  if (!participant || participant.identity !== session.server_identity) return;
  if (publication.kind !== LivekitClient.Track.Kind.Video || imageNameOf(publication) === null) return;
  if (!publication.isSubscribed) publication.setSubscribed(true);
}

function subscribeToMyTracks() {
  for (const participant of room.remoteParticipants.values()) {
    for (const publication of participant.trackPublications.values()) {
      subscribeIfMine(publication, participant);
    }
  }
}

function displayedFrames(video) {
  const quality = video.getVideoPlaybackQuality();
  return quality.totalVideoFrames - quality.droppedVideoFrames;
}

function updateRates() {
  const now = performance.now();
  for (const camera of cameras.values()) {
    const playback = camera.playback;
    if (!playback) continue;
    const video = playback.video;
    const frames = displayedFrames(video);
    const received = (Math.max(0, frames - playback.frames) * 1000) / (now - playback.time);
    playback.frames = frames;
    playback.time = now;
    if (!video.videoWidth || !video.videoHeight) {
      camera.rate.textContent = "";
      continue;
    }
    // The device re-sends an image whose stamp does not change, so the frames that arrive
    // are not the rate at which the images are updated: that one is measured by the device.
    const updates = camera.description?.update_rate;
    camera.rate.textContent =
      video.videoWidth +
      "x" +
      video.videoHeight +
      " @ " +
      (typeof updates === "number" ? updates.toFixed(1) : "-") +
      " fps (" +
      received.toFixed(1) +
      " frames/s received)";
  }
}

function onTrackSubscribed(track, publication, participant) {
  if (participant.identity !== session.server_identity || track.kind !== "video") return;
  const name = imageNameOf(publication);
  const camera = name === null ? undefined : cameras.get(name);
  if (!camera || !camera.checkbox.checked) return;
  const video = track.attach();
  video.autoplay = true;
  video.muted = true;
  video.playsInline = true;
  camera.track = track;
  camera.playback = { video, time: performance.now(), frames: displayedFrames(video) };
  camera.rate.textContent = "";
  camera.view.replaceChildren(video);
}

function onTrackUnsubscribed(track, publication) {
  track.detach();
  const name = imageNameOf(publication);
  const camera = name === null ? undefined : cameras.get(name);
  // The new track of an image can be subscribed before the old one is unsubscribed
  if (camera && camera.track === track) {
    showPlaceholder(camera, camera.checkbox.checked ? "Waiting for the images..." : "Off");
  }
}

async function connect() {
  setStatus("Connecting...");
  try {
    const response = await fetch("/api/session", { method: "POST", cache: "no-store" });
    if (!response.ok) throw new Error("Cannot create the session");
    session = await response.json();

    room = new LivekitClient.Room();
    room.on(LivekitClient.RoomEvent.TrackPublished, subscribeIfMine);
    room.on(LivekitClient.RoomEvent.TrackSubscribed, onTrackSubscribed);
    room.on(LivekitClient.RoomEvent.TrackUnsubscribed, onTrackUnsubscribed);
    room.on(LivekitClient.RoomEvent.ParticipantConnected, (participant) => {
      if (participant.identity !== session.server_identity) return;
      invalidateStreamRequest();
      syncStream();
    });
    room.on(LivekitClient.RoomEvent.Reconnecting, () => setStatus("Reconnecting...", "error"));
    room.on(LivekitClient.RoomEvent.Reconnected, () => {
      setStatus("Connected", "ok");
      invalidateStreamRequest();
      syncStream();
    });
    room.on(LivekitClient.RoomEvent.Disconnected, () => {
      setStatus("Disconnected", "error");
      for (const camera of cameras.values()) showPlaceholder(camera, "Disconnected");
      room = null;
      invalidateStreamRequest();
      setTimeout(connect, RECONNECT_PERIOD_MS);
    });

    // Nothing is received until this browser asks for it with its request
    await room.connect(session.server_url, session.participant_token, { autoSubscribe: false });
    setStatus("Connected", "ok");
    invalidateStreamRequest();
    syncStream();
  } catch (error) {
    setStatus("Cannot connect", "error");
    setMessage(
      "Cannot connect to the LiveKit server" +
        (session ? " at " + session.server_url : "") +
        ": " +
        (error.message || error)
    );
    room = null;
    setTimeout(connect, RECONNECT_PERIOD_MS);
  }
}

if (typeof LivekitClient === "undefined") {
  setStatus("Error", "error");
  setMessage("The LiveKit client library was not loaded.");
} else {
  elements.fps.addEventListener("change", syncStream);
  elements.width.addEventListener("change", syncStream);
  elements.zoom.addEventListener("change", () => {
    elements.cameras.style.setProperty("--zoom", elements.zoom.value);
  });
  window.addEventListener("resize", updateLayout);
  poll();
  setInterval(updateRates, POLL_PERIOD_MS);
  connect();
}
