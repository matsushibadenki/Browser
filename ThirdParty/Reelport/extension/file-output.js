// Browser lacks the File System Access save picker. Bound the memory used by
// generated downloads and hand the finished file to its native download manager.
const bufferLimit = 64 * 1024 * 1024;

export async function fileOutput(filename, mime, pickerOptions) {
  if (typeof showSaveFilePicker === "function") {
    return showSaveFilePicker({ ...pickerOptions, suggestedName: filename });
  }

  return {
    name: filename,
    async createWritable() {
      const chunks = [];
      let size = 0;
      return {
        async write(value) {
          const bytes = typeof value === "string" ? new TextEncoder().encode(value) : value;
          if (size + bytes.byteLength > bufferLimit) throw new Error("hlsBufferLimit");
          chunks.push(bytes.slice());
          size += bytes.byteLength;
        },
        async truncate(length) {
          while (size > length) {
            const chunk = chunks.pop();
            size -= chunk.byteLength;
            if (size < length) {
              chunks.push(chunk.subarray(0, length - size));
              size = length;
            }
          }
        },
        async close() {
          const url = URL.createObjectURL(new Blob(chunks, { type: mime }));
          chunks.length = 0;
          try {
            const id = await chrome.downloads.download({ url, filename, saveAs: true, conflictAction: "uniquify" });
            const [download] = await chrome.downloads.search({ id });
            if (!download || download.state === "interrupted") {
              throw new Error(download?.error || "The generated download could not be saved");
            }
          } finally {
            URL.revokeObjectURL(url);
          }
        },
        async abort() {
          chunks.length = 0;
        }
      };
    }
  };
}
