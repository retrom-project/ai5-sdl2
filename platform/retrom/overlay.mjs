// Retrom additions: GPL-2.0-or-later.
// Overlay root, overlay font, and 131072-byte BMP codepage mount resolution for ai5-host-v1.

export const AI5_TEXT_CODEPAGE_BYTES = 131072;

export function normalizeSafeRelativePath(value) {
  if (typeof value !== "string" || value.length === 0 || value.includes("\0")) {
    return null;
  }
  const normalized = value.replace(/\\/gu, "/");
  if (normalized.startsWith("/") || normalized.endsWith("/")) {
    return null;
  }
  const segments = normalized.split("/");
  if (segments.length === 0) {
    return null;
  }
  for (const seg of segments) {
    if (seg.length === 0 || seg === "." || seg === "..") {
      return null;
    }
  }
  return segments.join("/");
}

function isRetromInternalPath(relPath) {
  const low = relPath.toLowerCase();
  return low === ".retrom" || low.startsWith(".retrom/");
}

function isInsideRoot(relPath, root) {
  const lowPath = relPath.toLowerCase();
  const lowRoot = root.toLowerCase();
  return lowPath.startsWith(`${lowRoot}/`);
}

function relativeToRoot(relPath, root) {
  return relPath.slice(root.length + 1);
}

function isOverlayMetadataPath(relWithinRoot) {
  const low = relWithinRoot.toLowerCase();
  return low === "metadata" || low.startsWith("metadata/");
}

export function prepareOverlayMount({
  files,
  overlayRoots = [],
  overlayFontPath = null,
  textCodepagePath = null,
}) {
  if (!Array.isArray(files)) {
    throw new Error("AI5_FILES_INVALID");
  }
  if (!Array.isArray(overlayRoots)) {
    throw new Error("AI5_OVERLAY_ROOT_INVALID");
  }

  const normalizedRoots = [];
  const seenRoots = new Set();
  for (const root of overlayRoots) {
    const clean = normalizeSafeRelativePath(root);
    if (!clean) {
      throw new Error("AI5_OVERLAY_ROOT_INVALID");
    }
    const low = clean.toLowerCase();
    if (!seenRoots.has(low)) {
      seenRoots.add(low);
      normalizedRoots.push(clean);
    }
  }

  const normalizedFiles = [];
  const fileByLower = new Map();
  for (const file of files) {
    const clean = normalizeSafeRelativePath(file?.path);
    if (!clean) continue;
    const entry = {
      path: clean,
      rawPath: file.path,
      sizeBytes: Number(file.sizeBytes) || 0,
    };
    normalizedFiles.push(entry);
    const low = clean.toLowerCase();
    if (!fileByLower.has(low)) {
      fileByLower.set(low, entry);
    }
  }

  const resolveAuxPath = (rawPath, invalidCode, notFoundCode, expectedBytes = null) => {
    if (rawPath === null || rawPath === undefined || rawPath === "") {
      return null;
    }
    const clean = normalizeSafeRelativePath(rawPath);
    if (!clean) {
      throw new Error(invalidCode);
    }
    const mustBeUnderOverlay = normalizedRoots.length > 0 || isRetromInternalPath(clean);
    if (mustBeUnderOverlay && !normalizedRoots.some((root) => isInsideRoot(clean, root))) {
      throw new Error(invalidCode);
    }
    const found = fileByLower.get(clean.toLowerCase());
    if (!found) {
      throw new Error(notFoundCode);
    }
    if (expectedBytes !== null && found.sizeBytes !== expectedBytes) {
      throw new Error(invalidCode);
    }
    return found;
  };

  const fontEntry = resolveAuxPath(
    overlayFontPath,
    "AI5_OVERLAY_FONT_INVALID",
    "AI5_OVERLAY_FONT_NOT_FOUND",
  );
  const codepageEntry = resolveAuxPath(
    textCodepagePath,
    "AI5_TEXT_CODEPAGE_INVALID",
    "AI5_TEXT_CODEPAGE_NOT_FOUND",
    AI5_TEXT_CODEPAGE_BYTES,
  );

  const mountedFiles = [];
  const mountedLower = new Set();
  const addMount = (mountPath, entry) => {
    const low = mountPath.toLowerCase();
    if (mountedLower.has(low)) return;
    mountedLower.add(low);
    mountedFiles.push({
      mountPath,
      sourcePath: entry.rawPath,
      sizeBytes: entry.sizeBytes,
    });
  };

  // 1. Active overlay roots take highest priority over base game paths.
  for (const root of normalizedRoots) {
    for (const entry of normalizedFiles) {
      if (!isInsideRoot(entry.path, root)) continue;
      const rel = relativeToRoot(entry.path, root);
      if (!rel || isOverlayMetadataPath(rel)) continue;
      addMount(rel, entry);
    }
  }

  // 2. Base game files (strictly excluding .retrom/ so unpatched launches have zero .retrom/ leak).
  for (const entry of normalizedFiles) {
    if (isRetromInternalPath(entry.path)) continue;
    addMount(entry.path, entry);
  }

  // 3. Literal paths for active overlay font and codepage so CLI args can reference /game/<path>.
  if (fontEntry) {
    addMount(fontEntry.path, fontEntry);
  }
  if (codepageEntry) {
    addMount(codepageEntry.path, codepageEntry);
  }

  const extraCliArgs = [];
  if (fontEntry) {
    extraCliArgs.push(`--overlay-font=/game/${fontEntry.path}`);
  }
  if (codepageEntry) {
    extraCliArgs.push(`--codepage=/game/${codepageEntry.path}`);
  }

  return {
    mountedFiles,
    extraCliArgs,
    overlayFontMountPath: fontEntry ? `/game/${fontEntry.path}` : null,
    textCodepageMountPath: codepageEntry ? `/game/${codepageEntry.path}` : null,
  };
}
