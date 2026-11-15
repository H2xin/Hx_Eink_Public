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

const [blackInk, whiteInk, , redInk, blueInk] = PALETTE;
const redInkRG = redInk[0] - redInk[1];
const redInkBG = redInk[2] - redInk[1];
const blueInkRG = blueInk[0] - blueInk[1];
const blueInkBG = blueInk[2] - blueInk[1];
const chromaDeterminant = redInkRG * blueInkBG - redInkBG * blueInkRG;

function luma(r, g, b) {
	return r * 0.2126 + g * 0.7152 + b * 0.0722;
}

const blackLuma = luma(...blackInk);
const whiteLuma = luma(...whiteInk);
const redLuma = luma(...redInk);
const blueLuma = luma(...blueInk);

// 排除蓝分量很少的红色和红分量很少的蓝色，淡紫边缘平滑过渡。
function magentaBlend(redChroma, blueChroma) {
	const minimum = Math.max(10, Math.max(redChroma, blueChroma) / 8);
	const overlap = Math.min(redChroma, blueChroma) - minimum;
	return Math.max(0, Math.min(1, overlap / (38 - minimum)));
}

// 紫色和玫红的红、蓝分量同时高于绿。沿原色相压缩饱和度，
// 让该颜色落在红墨、蓝墨和黑白墨能混出的范围，再交给误差扩散。
function fitMagentaToPalette(work, offset) {
	const r = work[offset];
	const g = work[offset + 1];
	const b = work[offset + 2];
	const redChroma = r - g;
	const blueChroma = b - g;
	const blend = magentaBlend(redChroma, blueChroma);
	if (blend === 0) {
		return;
	}
	const redWeight = (blueInkBG * redChroma - blueInkRG * blueChroma) / chromaDeterminant;
	const blueWeight = (redInkRG * blueChroma - redInkBG * redChroma) / chromaDeterminant;
	const colorWeight = redWeight + blueWeight;
	const colorLuma = redWeight * redLuma + blueWeight * blueLuma;
	const targetLuma = Math.max(blackLuma, Math.min(whiteLuma, luma(r, g, b)));
	// 给黑白留出足够的比例，按可用亮度求饱和度上限。
	const scale = Math.min(1,
		(targetLuma - blackLuma) / (colorLuma - colorWeight * blackLuma),
		(whiteLuma - targetLuma) / (colorWeight * whiteLuma - colorLuma));
	const whiteWeight = (targetLuma - blackLuma - scale * (colorLuma - colorWeight * blackLuma)) /
		(whiteLuma - blackLuma);
	const blackWeight = 1 - scale * colorWeight - whiteWeight;
	for (let channel = 0; channel < 3; channel++) {
		const mapped = scale * (redInk[channel] * redWeight + blueInk[channel] * blueWeight)
			+ whiteInk[channel] * whiteWeight + blackInk[channel] * blackWeight;
		work[offset + channel] += blend * (mapped - work[offset + channel]);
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
export function quantizePixels(rgba, dither, strength = 1) {
	const count = PANEL_WIDTH * PANEL_HEIGHT;
	const work = new Float32Array(count * 3);
	const preview = new Uint8ClampedArray(count * 4);
	const codes = new Uint8Array(count);
	const useDither = dither === true && strength > 0;
	for (let i = 0; i < count; i++) {
		work[i * 3] = rgba[i * 4];
		work[i * 3 + 1] = rgba[i * 4 + 1];
		work[i * 3 + 2] = rgba[i * 4 + 2];
		if (useDither) {
			fitMagentaToPalette(work, i * 3);
		}
	}

	for (let y = 0; y < PANEL_HEIGHT; y++) {
		for (let x = 0; x < PANEL_WIDTH; x++) {
			const i = y * PANEL_WIDTH + x;
			const r = Math.max(0, Math.min(255, work[i * 3]));
			const g = Math.max(0, Math.min(255, work[i * 3 + 1]));
			const b = Math.max(0, Math.min(255, work[i * 3 + 2]));
			let selected = 0;
			let nearest = Infinity;
			let yellowGreenPenalty = 0;
			if (useDither) {
				const source = i * 4;
				const green = rgba[source + 1];
				const blend = magentaBlend(rgba[source] - green, rgba[source + 2] - green);
				// 降低强玫紫区域的黄绿倾向，抖动强度调低时也优先用红蓝混色。
				yellowGreenPenalty = Math.max(0, 2 * blend - 1) * 39200;
			}
			for (let c = 0; c < PALETTE.length; c++) {
				let distance = (r - PALETTE[c][0]) ** 2 +
					(g - PALETTE[c][1]) ** 2 + (b - PALETTE[c][2]) ** 2;
				if (INK_CODES[c] === 2 || INK_CODES[c] === 6) {
					distance += yellowGreenPenalty;
				}
				if (distance < nearest) {
					nearest = distance;
					selected = c;
				}
			}
			codes[i] = INK_CODES[selected];
			preview[i * 4] = PALETTE[selected][0];
			preview[i * 4 + 1] = PALETTE[selected][1];
			preview[i * 4 + 2] = PALETTE[selected][2];
			preview[i * 4 + 3] = 255;
			if (useDither) {
				const error = [(r - PALETTE[selected][0]) * strength,
					(g - PALETTE[selected][1]) * strength, (b - PALETTE[selected][2]) * strength];
				for (let channel = 0; channel < 3; channel++) {
					if (x + 1 < PANEL_WIDTH) {
						work[(i + 1) * 3 + channel] += error[channel] * 7 / 16;
					}
					if (y + 1 < PANEL_HEIGHT) {
						if (x > 0) {
							work[(i + PANEL_WIDTH - 1) * 3 + channel] += error[channel] * 3 / 16;
						}
						work[(i + PANEL_WIDTH) * 3 + channel] += error[channel] * 5 / 16;
						if (x + 1 < PANEL_WIDTH) {
							work[(i + PANEL_WIDTH + 1) * 3 + channel] += error[channel] / 16;
						}
					}
				}
			}
		}
	}
	return {preview, codes};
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
