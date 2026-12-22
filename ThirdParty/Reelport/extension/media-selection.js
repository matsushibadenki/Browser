const AUXILIARY_SIZE_BYTES = 2 * 1024 * 1024;

function candidatePriority(candidate) {
  if (candidate.playingSource) return 4;
  if (candidate.playerSource) return 3;
  if (candidate.kind === "hls") return 2;
  return candidate.source === "page" ? 1 : 0;
}

export function playlistRelationships(candidates, playlists) {
  const byUrl = new Map();
  for (const candidate of candidates) {
    if (candidate.kind !== "hls") continue;
    const playlist = playlists.get(candidate.url);
    if (!playlist) continue;
    byUrl.set(candidate.url, playlist);
    if (playlist.resolvedUrl) byUrl.set(playlist.resolvedUrl, playlist);
  }
  const variants = new Set();
  const fragments = new Set();
  for (const playlist of new Set(byUrl.values())) {
    if (playlist.variants) {
      const childUrls = new Set(playlist.variants.flatMap(variant =>
        [variant.url, ...(variant.audioTracks || []).map(track => track.url).filter(Boolean)]));
      for (const url of childUrls) {
        const child = byUrl.get(url);
        // Keep a child visible until a usable parent-and-child relationship is confirmed.
        if (child?.segments) {
          variants.add(url);
          if (child.url) variants.add(child.url);
          if (child.resolvedUrl) variants.add(child.resolvedUrl);
        }
      }
    } else {
      if (playlist.map) fragments.add(playlist.map.url);
      for (const segment of playlist.segments) fragments.add(segment.url);
    }
  }
  return { variants, fragments };
}

export function selectMediaCandidates(candidates, playlists) {
  const { variants, fragments } = playlistRelationships(candidates, playlists);
  const ordered = [...candidates].sort((a, b) => candidatePriority(b) - candidatePriority(a));
  const seen = new Set();
  const selected = [];
  const auxiliary = [];
  for (const candidate of ordered) {
    const playlist = playlists.get(candidate.url);
    const resource = playlist?.resolvedUrl || candidate.resolvedUrl || candidate.url;
    const isAuxiliary = !candidate.playerSource && (candidate.kind === "hls"
      ? variants.has(candidate.url) || variants.has(resource)
      : fragments.has(candidate.url) || fragments.has(resource) ||
        (candidate.bytes > 0 && candidate.bytes < AUXILIARY_SIZE_BYTES && !candidate.explicitDownload));
    const identity = candidate.kind + ":" + candidate.ext + ":" + resource;
    if (isAuxiliary || seen.has(identity)) {
      auxiliary.push(candidate);
    } else {
      selected.push(candidate);
      seen.add(identity);
    }
  }
  return { ordered, selected, auxiliary };
}
