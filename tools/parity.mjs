// Parity harness: run the Rust cfg parser (compiled to WebAssembly) over every
// notes.cfg in a Beat Banger install and compare the counts with the reference
// numbers produced by the Python loader, which match the C engine's boot log.
//
// Invoked by `python tools/bbforge.py parity`; expects WASM, DATA and EXPECTED
// in the environment.
import { Glob } from "bun";

const wasmPath = process.env.WASM;
const dataRoot = process.env.DATA;
const expected = await Bun.file(process.env.EXPECTED).json();

const { instance } = await WebAssembly.instantiate(await Bun.file(wasmPath).arrayBuffer(), {});
const { rs_cfg_summary, memory } = instance.exports;

function summary(bytes) {
  const text = 65536;
  new Uint8Array(memory.buffer).set(bytes, text);
  const out = 128;
  const rc = rs_cfg_summary(text, bytes.length, out, out + 4);
  const view = new DataView(memory.buffer);
  return { rc, charts: view.getInt32(out, true), notes: view.getInt32(out + 4, true) };
}

let pass = 0;
let fail = 0;
const glob = new Glob("**/config/notes.cfg");
for await (const file of glob.scan(dataRoot)) {
  const rel = file.replace(/\\/g, "/").replace(/\/config\/notes\.cfg$/, "");
  const got = summary(new Uint8Array(await Bun.file(`${dataRoot}/${file}`).arrayBuffer()));
  const want = expected[rel];
  const ok = got.rc === 0 && want && got.charts === want[0] && got.notes === want[1];
  ok ? pass++ : fail++;
  console.log(
    `${ok ? "ok  " : "FAIL"} ${rel.padEnd(24)} rust=${got.charts}/${got.notes} ` +
      `reference=${want ? want.join("/") : "missing"} rc=${got.rc}`,
  );
}
console.log(`\n${pass} matched, ${fail} mismatched`);
process.exit(fail === 0 ? 0 : 1);
