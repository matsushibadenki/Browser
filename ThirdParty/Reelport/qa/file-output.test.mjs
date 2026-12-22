import assert from "node:assert/strict";
import { test } from "node:test";
import { fileOutput } from "../extension/file-output.js";

test("saves the completed prefix through the download manager", async t => {
  t.after(() => { delete globalThis.chrome; });
  let blobUrl;
  let state = "complete";
  globalThis.chrome = {
    downloads: {
      async download(options) {
        blobUrl = options.url;
        const { filename, saveAs, conflictAction } = options;
        assert.deepEqual({ filename, saveAs, conflictAction },
          { filename: "clip.ts", saveAs: true, conflictAction: "uniquify" });
        assert.deepEqual(new Uint8Array(await (await fetch(blobUrl)).arrayBuffer()), Uint8Array.of(1, 2, 3));
        return 1;
      },
      async search(query) {
        assert.deepEqual(query, { id: 1 });
        return [{ state, error: state === "interrupted" ? "FILE_FAILED" : undefined }];
      }
    }
  };
  const handle = await fileOutput("clip.ts", "video/mp2t", {});
  const output = await handle.createWritable();
  const chunk = Uint8Array.of(1, 2);
  await output.write(chunk);
  chunk.fill(0);
  await output.write(Uint8Array.of(3, 4, 5));
  await output.truncate(3);
  await output.close();
  await assert.rejects(fetch(blobUrl));

  state = "interrupted";
  const failingOutput = await handle.createWritable();
  await failingOutput.write(Uint8Array.of(1, 2, 3));
  await assert.rejects(failingOutput.close(), /FILE_FAILED/);
  await assert.rejects(fetch(blobUrl));
});

test("limits the buffered output before copying the chunk", async () => {
  const handle = await fileOutput("clip.ts", "video/mp2t", {});
  const output = await handle.createWritable();
  await assert.rejects(output.write({ byteLength: 64 * 1024 * 1024 + 1 }), /hlsBufferLimit/);
  await output.abort();
});
