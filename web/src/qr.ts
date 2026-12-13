// EC level M, versions 1-10: [EC codewords per block, blocks, data codewords per block, blocks, data codewords per block]
const BLOCKS_M = [
  [], [10, 1, 16, 0, 0], [16, 1, 28, 0, 0], [26, 1, 44, 0, 0], [18, 2, 32, 0, 0], [24, 2, 43, 0, 0],
  [16, 4, 27, 0, 0], [18, 4, 31, 0, 0], [22, 2, 38, 2, 39], [22, 3, 36, 2, 37], [26, 4, 43, 1, 44]
];
const ALIGN_TABLE: number[][] = [
  [], [], [6, 18], [6, 22], [6, 26], [6, 30], [6, 34],
  [6, 22, 38], [6, 24, 42], [6, 26, 46], [6, 28, 50]
];

function gfMul(a: number, b: number): number {
  let result = 0;
  for (let i = 0; i < 8; i++) {
    if (b & 1)
      result ^= a;
    const hi = a & 0x80;
    a = (a << 1) & 0xff;
    if (hi)
      a ^= 0x1d;
    b >>= 1;
  }
  return result;
}

function reedSolomon(data: number[], ecCount: number): number[] {
  const ecc = new Array(ecCount).fill(0);
  let generator = [1];
  let root = 1;
  for (let i = 0; i < ecCount; i++) {
    const next = new Array(generator.length + 1).fill(0);
    for (let j = 0; j < generator.length; j++) {
      next[j] ^= generator[j];
      next[j + 1] ^= gfMul(generator[j], root);
    }
    generator = next;
    root = gfMul(root, 2);
  }
  for (const byte of data) {
    const factor = byte ^ ecc[0];
    ecc.shift();
    ecc.push(0);
    for (let i = 0; i < ecCount; i++)
      ecc[i] ^= gfMul(generator[i + 1] ?? 0, factor);
  }
  return ecc;
}

// 18-bit version information: 6-bit version + 12-bit BCH remainder (generator 0x1f25).
function versionInfo(version: number): number {
  let rem = version;
  for (let i = 0; i < 12; i++)
    rem = (rem << 1) ^ ((rem >>> 11) * 0x1f25);
  return (version << 12) | rem;
}

export function encodeQrModules(text: string): boolean[][] {
  const bytes = Array.from(new TextEncoder().encode(text));
  const lengthBits = (v: number) => (v < 10 ? 8 : 16);
  const dataWords = (v: number) => BLOCKS_M[v][1] * BLOCKS_M[v][2] + BLOCKS_M[v][3] * BLOCKS_M[v][4];
  let version = 1;
  while (version <= 10 && 4 + lengthBits(version) + bytes.length * 8 > dataWords(version) * 8)
    version++;
  if (version > 10)
    throw new Error("QR payload too long");
  const bits: number[] = [];
  const push = (value: number, length: number) => {
    for (let i = length - 1; i >= 0; i--)
      bits.push((value >> i) & 1);
  };
  push(0b0100, 4);
  push(bytes.length, lengthBits(version));
  for (const byte of bytes)
    push(byte, 8);
  const totalBits = dataWords(version) * 8;
  for (let i = 0; i < 4 && bits.length < totalBits; i++)
    bits.push(0);
  while (bits.length % 8)
    bits.push(0);
  for (let i = 0; bits.length < totalBits; i++)
    push(i % 2 ? 0x11 : 0xec, 8);
  const data: number[] = [];
  for (let i = 0; i < bits.length; i += 8) {
    let value = 0;
    for (let j = 0; j < 8; j++)
      value = (value << 1) | bits[i + j];
    data.push(value);
  }
  // Split into blocks, add EC per block, then interleave data and EC codewords across blocks.
  const [ecCount, count1, length1, count2, length2] = BLOCKS_M[version];
  const blocks: number[][] = [];
  for (let i = 0, pos = 0; i < count1 + count2; i++) {
    const length = i < count1 ? length1 : length2;
    blocks.push(data.slice(pos, pos + length));
    pos += length;
  }
  const eccs = blocks.map((block) => reedSolomon(block, ecCount));
  const code: number[] = [];
  for (let i = 0; i < Math.max(length1, length2); i++)
    for (const block of blocks)
      if (i < block.length)
        code.push(block[i]);
  for (let i = 0; i < ecCount; i++)
    for (const ecc of eccs)
      code.push(ecc[i]);
  const size = 17 + version * 4;
  const modules = Array.from({ length: size }, () => new Array<boolean>(size).fill(false));
  const reserved = Array.from({ length: size }, () => new Array<boolean>(size).fill(false));
  const set = (x: number, y: number, dark: boolean, reserve = true) => {
    if (x < 0 || y < 0 || x >= size || y >= size)
      return;
    modules[y][x] = dark;
    if (reserve)
      reserved[y][x] = true;
  };
  const finder = (ox: number, oy: number) => {
    for (let y = -1; y <= 7; y++)
      for (let x = -1; x <= 7; x++) {
        const dark = x >= 0 && x <= 6 && y >= 0 && y <= 6
          && (x === 0 || x === 6 || y === 0 || y === 6 || (x >= 2 && x <= 4 && y >= 2 && y <= 4));
        set(ox + x, oy + y, dark);
      }
  };
  finder(0, 0);
  finder(size - 7, 0);
  finder(0, size - 7);
  for (let i = 8; i < size - 8; i++) {
    set(i, 6, i % 2 === 0);
    set(6, i, i % 2 === 0);
  }
  for (const y of ALIGN_TABLE[version])
    for (const x of ALIGN_TABLE[version]) {
      if ((x < 9 && y < 9) || (x > size - 10 && y < 9) || (x < 9 && y > size - 10))
        continue;
      for (let dy = -2; dy <= 2; dy++)
        for (let dx = -2; dx <= 2; dx++)
          set(x + dx, y + dy, Math.max(Math.abs(dx), Math.abs(dy)) !== 1);
    }
  if (version >= 7) {
    const info = versionInfo(version);
    for (let i = 0; i < 18; i++) {
      const dark = ((info >> i) & 1) === 1;
      set(size - 11 + (i % 3), Math.floor(i / 3), dark);
      set(Math.floor(i / 3), size - 11 + (i % 3), dark);
    }
  }
  set(8, size - 8, true);
  for (let i = 0; i < 8; i++) {
    reserved[8][i] = true;
    reserved[i][8] = true;
    reserved[8][size - 1 - i] = true;
    reserved[size - 1 - i][8] = true;
  }
  reserved[8][8] = true;
  // Data placement; modules left after the last codeword (remainder bits) are 0 before masking.
  let bit = 0;
  const total = code.length * 8;
  for (let col = size - 1; col > 0; col -= 2) {
    if (col === 6)
      col--;
    for (let rowPass = 0; rowPass < size; rowPass++) {
      const upward = Math.floor((size - 1 - col) / 2) % 2 === 0;
      const y = upward ? size - 1 - rowPass : rowPass;
      for (let dx = 0; dx < 2; dx++) {
        const x = col - dx;
        if (reserved[y][x])
          continue;
        const dark = bit < total && ((code[bit >> 3] >> (7 - (bit % 8))) & 1) === 1;
        const mask = ((y + x) % 2) === 0;
        set(x, y, dark !== mask, false);
        bit++;
      }
    }
  }
  // Format information for EC level M (00) + mask 0 (000), after BCH and the 0x5412 XOR.
  const format = 0b101010000010010;
  const formatBit = (index: number) => ((format >> index) & 1) === 1;
  const writeFormat = (x: number, y: number, index: number) => {
    if (x >= 0 && y >= 0 && x < size && y < size)
      modules[y][x] = formatBit(index);
  };
  for (let i = 0; i <= 5; i++)
    writeFormat(8, i, i);
  writeFormat(8, 7, 6);
  writeFormat(8, 8, 7);
  writeFormat(7, 8, 8);
  for (let i = 9; i < 15; i++)
    writeFormat(14 - i, 8, i);
  for (let i = 0; i < 8; i++)
    writeFormat(size - 1 - i, 8, i);
  for (let i = 8; i < 15; i++)
    writeFormat(8, size - 15 + i, i);
  modules[size - 8][8] = true;
  return modules;
}

export function drawQr(canvas: HTMLCanvasElement, text: string, maxPx = 180): void {
  const modules = encodeQrModules(text);
  const size = modules.length;
  // Phone cameras need the standard four-module quiet zone on a dark page.
  const quiet = 4;
  const scale = Math.max(2, Math.floor(maxPx / (size + quiet * 2)));
  canvas.width = (size + quiet * 2) * scale;
  canvas.height = (size + quiet * 2) * scale;
  const context = canvas.getContext("2d");
  if (!context)
    return;
  context.fillStyle = "#fff";
  context.fillRect(0, 0, canvas.width, canvas.height);
  context.fillStyle = "#111";
  for (let y = 0; y < size; y++)
    for (let x = 0; x < size; x++)
      if (modules[y][x])
        context.fillRect((x + quiet) * scale, (y + quiet) * scale, scale, scale);
}
