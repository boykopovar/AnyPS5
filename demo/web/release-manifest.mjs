const MAX_ASSET_BYTES = 512 * 1024 * 1024;
const targets = ["linux", "windows"];

export function validReleaseTag(tag) {
  return typeof tag === "string" && /^v[0-9A-Za-z][0-9A-Za-z._-]*$/u.test(tag) && !tag.endsWith(".");
}

export function validReleaseInfo(release) {
  return Boolean(release && typeof release === "object" && !Array.isArray(release) && validReleaseTag(release.tag)
    && targets.every(target => {
      const size = release.platforms?.[target]?.expandedBytes;
      return Number.isSafeInteger(size) && size >= 0 && size <= MAX_ASSET_BYTES;
    }));
}

export function releaseAsset(release, target) {
  if ((target !== "linux" && target !== "windows") || !release || typeof release !== "object" || !validReleaseTag(release.tag)) return null;
  const asset = release.platforms?.[target];
  if (!asset || typeof asset.sha256 !== "string" || !/^[a-f0-9]{64}$/u.test(asset.sha256)
      || asset.path !== `libraries/${target}-${asset.sha256}.zip`
      || !Number.isSafeInteger(asset.size) || asset.size <= 0 || asset.size > MAX_ASSET_BYTES
      || !Number.isSafeInteger(asset.expandedBytes) || asset.expandedBytes < 0 || asset.expandedBytes > MAX_ASSET_BYTES) return null;
  return asset;
}
