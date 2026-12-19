export const PANEL_WIDTH = 720;
export const PANEL_HEIGHT = 480;
export const FRAME_BYTES = PANEL_WIDTH * PANEL_HEIGHT / 2;

// 与现有电脑端工具一致的近似墨色；实际发给屏幕的是对应原生色码。
export const PALETTE = [
	[18, 20, 22],
	[250, 249, 242],
	[241, 211, 31],
	[194, 48, 40],
	[40, 82, 161],
	[49, 130, 88],
];
export const INK_CODES = [0, 1, 2, 3, 5, 6];

const [blackInk, whiteInk, , redInk, blueInk, greenInk] = PALETTE;

function luma(r, g, b) {
	return r * 0.2126 + g * 0.7152 + b * 0.0722;
}

function ramp(value, start, width) {
	return Math.max(0, Math.min(1, (value - start) / width));
}

const blackLuma = luma(...blackInk);
const whiteLuma = luma(...whiteInk);

// 色度取 R-G 与 B-G；两种彩墨的系数给出源颜色需要的混合方向。
function inkPair(a, b) {
	const ax = a[0] - a[1], ay = a[2] - a[1];
	const bx = b[0] - b[1], by = b[2] - b[1];
	return {a, b, ax, ay, bx, by, det: ax * by - bx * ay, la: luma(...a), lb: luma(...b)};
}

const magentaInks = inkPair(redInk, blueInk);
const cyanInks = inkPair(greenInk, blueInk);

function magentaBlend(redChroma, blueChroma) {
	const minimum = Math.max(10, Math.max(redChroma, blueChroma) / 8);
	return ramp(Math.min(redChroma, blueChroma), minimum, 38 - minimum);
}

// 沿色相方向压缩超出墨色范围的饱和度，用余下的黑白墨维持亮度。
function fitInkPair(rgb, pair, blend) {
	const x = rgb[0] - rgb[1], y = rgb[2] - rgb[1];
	const a = (pair.by * x - pair.bx * y) / pair.det;
	const b = (pair.ax * y - pair.ay * x) / pair.det;
	if (a <= 0 || b <= 0) return;
	const light = a * (pair.la - blackLuma) + b * (pair.lb - blackLuma);
	const dark = a * (whiteLuma - pair.la) + b * (whiteLuma - pair.lb);
	const tone = Math.max(blackLuma, Math.min(whiteLuma, luma(rgb[0], rgb[1], rgb[2])));
	const scale = Math.min(1, (tone - blackLuma) / light, (whiteLuma - tone) / dark);
	const white = (tone - blackLuma - scale * light) / (whiteLuma - blackLuma);
	const black = 1 - scale * (a + b) - white;
	for (let c = 0; c < 3; c++) {
		const mapped = scale * (a * pair.a[c] + b * pair.b[c]) + white * whiteInk[c] + black * blackInk[c];
		rgb[c] += blend * (mapped - rgb[c]);
	}
}

// 在六色量化前调整照片；保留透明度，让画布空白区域仍使用白色背景。
export function adjustPixels(rgba, brightness, contrast, saturation) {
	const offset = brightness * 255 / 100;
	const gain = contrast / 100;
	const colorGain = saturation / 100;
	for (let i = 0; i < rgba.length; i += 4) {
		if (rgba[i + 3] === 0) {
			continue;
		}
		const r = (rgba[i] - 127.5) * gain + 127.5 + offset;
		const g = (rgba[i + 1] - 127.5) * gain + 127.5 + offset;
		const b = (rgba[i + 2] - 127.5) * gain + 127.5 + offset;
		const gray = luma(r, g, b);
		rgba[i] = gray + (r - gray) * colorGain;
		rgba[i + 1] = gray + (g - gray) * colorGain;
		rgba[i + 2] = gray + (b - gray) * colorGain;
	}
}

// RGB 六色匹配及 Floyd–Steinberg 误差扩散，默认 100% 保留完整渐变层次。
export function quantizePixels(rgba, dither, strength = 1, portrait = false) {
	const count = PANEL_WIDTH * PANEL_HEIGHT;
	const preview = new Uint8ClampedArray(count * 4);
	const codes = new Uint8Array(count);
	const useDither = dither === true && strength > 0;
	const target = new Float32Array(3);
	const penalty = new Float32Array(PALETTE.length);
	// 两行误差缓冲，首尾各留一个像素承接扩散到画面外的误差。
	let row = new Float32Array((PANEL_WIDTH + 2) * 3);
	let next = new Float32Array(row.length);
	for (let y = 0; y < PANEL_HEIGHT; y++) {
		// 人像逐行反向扩散，减轻平滑区域的单向纹路。
		let direction = 1;
		let x = 0;
		if (portrait === true && useDither && y % 2 === 1) {
			direction = -1;
			x = PANEL_WIDTH - 1;
		}
		const step = direction * 3;
		for (; x >= 0 && x < PANEL_WIDTH; x += direction) {
			const i = y * PANEL_WIDTH + x;
			const offset = (x + 1) * 3;
			const r = rgba[i * 4], g = rgba[i * 4 + 1], b = rgba[i * 4 + 2];
			target[0] = r;
			target[1] = g;
			target[2] = b;
			if (useDither) {
				const spread = Math.max(r, g, b) - Math.min(r, g, b);
				const gray = 1 - ramp(spread, 2, 12);
				// 亮部即使带一点暖调也不许彩墨参与，否则白和浅灰会被绿墨点脏。
				const light = ramp(luma(r, g, b), 195, 35) * (1 - ramp(spread, 25, 45));
				let pale = Math.max(gray, light);
				let skin = 0;
				if (portrait === true) {
					// 浅暖色保留红黄墨，近灰背景仍走黑白轴。深色只抬起接近墨黑的层次。
					const tone = luma(r, g, b);
					skin = ramp(r - g, 5, 15) * ramp(g - b, -5, 10)
						* ramp(tone, 38, 42) * ramp(252 - tone, 0, 22);
					const shadow = ramp(51 - tone, 0, 20) * ramp(42 - spread, 0, 18);
					pale = Math.max(gray, shadow, light * (1 - skin));
					const lift = 14 * ramp(tone, 0, 18) * ramp(85 - tone, 0, 57);
					for (let c = 0; c < 3; c++) {
						target[c] += lift;
					}
				}
				// 绿色系少让黄墨参与，否则绿与黄混出橄榄色的黄绿。
				const leaf = ramp(g - Math.max(r, b), 8, 30);
				const warm = ramp(r - g, 7, 20) * ramp(g - b, 3, 12);
				const purple = magentaBlend(r - g, b - g);
				const cyan = ramp(Math.min(g - r, b - r), 15, 40) * ramp(Math.min(g, b), 85, 60)
					* ramp((g - r) / Math.max(1, b - r), 0.6, 0.3);
				// 最大 RGB 距离为 3 × 255²。纯灰和亮部排除彩墨；暖肤色只抑制蓝、绿，边缘逐渐放开。
				const exclude = 3 * 255 ** 2 + 1;
				const purplePenalty = Math.max(0, 2 * purple - 1) * 39200;
				penalty[2] = pale * exclude + purplePenalty + leaf * 60000;
				penalty[3] = pale * exclude + leaf * exclude;
				penalty[4] = Math.max(pale, warm, skin) * exclude + leaf * 60000;
				penalty[5] = Math.max(pale, warm, skin) * exclude + purplePenalty;
				if (pale > 0) {
					const white = ramp(luma(target[0], target[1], target[2]), blackLuma, whiteLuma - blackLuma);
					for (let c = 0; c < 3; c++) {
						const base = blackInk[c] + white * (whiteInk[c] - blackInk[c]);
						target[c] += pale * (base - target[c]);
					}
				}
				if (purple > 0) fitInkPair(target, magentaInks, purple);
				if (cyan > 0) fitInkPair(target, cyanInks, cyan);
				// 饱和色保留少量越界误差，避免每步截断后颜色向灰色偏移。
				const margin = 32;
				for (let c = 0; c < 3; c++) {
					target[c] = Math.max(-margin, Math.min(255 + margin, target[c] + row[offset + c]));
				}
			}
			let selected = 0;
			let nearest = Infinity;
			for (let c = 0; c < PALETTE.length; c++) {
				const ink = PALETTE[c];
				const distance = (target[0] - ink[0]) ** 2 + (target[1] - ink[1]) ** 2
					+ (target[2] - ink[2]) ** 2 + penalty[c];
				if (distance < nearest) {
					nearest = distance;
					selected = c;
				}
			}
			codes[i] = INK_CODES[selected];
			const ink = PALETTE[selected];
			for (let c = 0; c < 3; c++) {
				preview[i * 4 + c] = ink[c];
				if (useDither) {
					const j = offset + c;
					const error = (target[c] - ink[c]) * strength / 16;
					row[j + step] += error * 7;
					next[j - step] += error * 3;
					next[j] += error * 5;
					next[j + step] += error;
				}
			}
			preview[i * 4 + 3] = 255;
		}
		const previous = row;
		row = next;
		next = previous;
		next.fill(0);
	}
	return {preview, codes};
}

// 六色人像预设：量化前只平滑局部色度，保留亮度、五官边缘与发丝。
export function denoisePortraitChroma(rgba) {
	const width = PANEL_WIDTH;
	const count = width * PANEL_HEIGHT;
	const light = new Float32Array(count);
	const filtered = rgba.slice();
	for (let i = 0; i < count; i++) {
		const offset = i * 4;
		light[i] = luma(rgba[offset], rgba[offset + 1], rgba[offset + 2]);
	}
	for (let y = 1; y < PANEL_HEIGHT - 1; y++) {
		for (let x = 1; x < width - 1; x++) {
			const i = y * width + x;
			const offset = i * 4;
			const r = rgba[offset], g = rgba[offset + 1], b = rgba[offset + 2];
			const tone = light[i];
			// 权重优先覆盖暖肤色中间调，避开高饱和唇色与深色区域。
			const warm = ramp(r - g, 6, 13) * ramp(g - b, 1, 8) * ramp(54 - (r - g), 0, 20);
			const midtone = ramp(tone, 58, 46) * ramp(246 - tone, 0, 22);
			if (warm * midtone === 0) continue;

			let totalWeight = 0;
			let redShift = 0, blueShift = 0;
			let edge = 0;
			for (let dy = -1; dy <= 1; dy++) {
				for (let dx = -1; dx <= 1; dx++) {
					if (dx === 0 && dy === 0) continue;
					const neighbor = i + dy * width + dx;
					const sample = neighbor * 4;
					const lightDelta = light[neighbor] - tone;
					edge = Math.max(edge, Math.abs(lightDelta));
					const redDelta = rgba[sample] - r - lightDelta;
					const blueDelta = rgba[sample + 2] - b - lightDelta;
					const weight = ramp(1 - Math.abs(lightDelta) / 22, 0, 1)
						* ramp(1 - Math.max(Math.abs(redDelta), Math.abs(blueDelta)) / 28, 0, 1);
					totalWeight += weight;
					redShift += weight * redDelta;
					blueShift += weight * blueDelta;
				}
			}
			// 遇到明显亮度边缘时停止平滑。用绿通道抵消红蓝调整对亮度的影响。
			const mix = 0.8 * warm * midtone * ramp(31 - edge, 0, 17) / (totalWeight + 1);
			filtered[offset] = r + mix * redShift;
			filtered[offset + 1] = g - mix * (0.2126 * redShift + 0.0722 * blueShift) / 0.7152;
			filtered[offset + 2] = b + mix * blueShift;
		}
	}
	return filtered;
}

// 保持已验证的 720 像素行宽：从右下向左上扫描，高四位像素先发送。
export function packFrame(codes) {
	const payload = new Uint8Array(FRAME_BYTES);
	for (let i = 0; i < payload.length; i++) {
		const pixel = codes.length - 1 - i * 2;
		payload[i] = (codes[pixel] << 4) | codes[pixel - 1];
	}
	return payload;
}

// 按打包的逆序恢复六色像素，竖放照片按保存时的方向旋转回来。
export function unpackFrame(payload, portrait) {
	if (payload.length !== FRAME_BYTES) {
		throw new Error('照片帧长度不正确。');
	}
	const inkByCode = new Map(INK_CODES.map((code, index) => [code, PALETTE[index]]));
	const pixels = new Uint8ClampedArray(PANEL_WIDTH * PANEL_HEIGHT * 4);
	for (let pixel = 0; pixel < PANEL_WIDTH * PANEL_HEIGHT; pixel++) {
		const reversed = PANEL_WIDTH * PANEL_HEIGHT - 1 - pixel;
		const packed = payload[reversed >> 1];
		const code = (reversed & 1) ? packed & 0x0f : packed >> 4;
		const ink = inkByCode.get(code);
		if (ink === undefined) {
			throw new Error('照片包含无效的墨色。');
		}
		let offset = pixel * 4;
		if (portrait) {
			const x = pixel % PANEL_WIDTH;
			const y = Math.floor(pixel / PANEL_WIDTH);
			offset = (x * PANEL_HEIGHT + PANEL_HEIGHT - 1 - y) * 4;
		}
		pixels.set(ink, offset);
		pixels[offset + 3] = 255;
	}
	return pixels;
}

// 对原生帧无损压缩；连续 3～130 字节用两个字节表示，杂乱图片自动保留 RAW。
export function encodeFrame(raw) {
	const output = new Uint8Array(raw.length + Math.ceil(raw.length / 128));
	let position = 0;
	let written = 0;
	while (position < raw.length) {
		let run = 1;
		while (run < 130 && position + run < raw.length && raw[position + run] === raw[position]) {
			run++;
		}
		if (run >= 3) {
			output[written++] = 0x80 | (run - 3);
			output[written++] = raw[position];
			position += run;
		} else {
			const start = position++;
			while (position < raw.length && position - start < 128) {
				if (position + 2 < raw.length && raw[position] === raw[position + 1] && raw[position] === raw[position + 2]) {
					break;
				}
				position++;
			}
			output[written++] = position - start - 1;
			output.set(raw.subarray(start, position), written);
			written += position - start;
		}
	}
	if (written < raw.length) {
		return {payload: output.slice(0, written), type: 'application/x-eink-rle'};
	}
	return {payload: raw, type: 'application/octet-stream'};
}
