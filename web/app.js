import {PANEL_WIDTH, PANEL_HEIGHT, FRAME_BYTES, adjustPixels, quantizePixels, packFrame, encodeFrame} from './image.js';

const fileInput = document.querySelector('#file');
const imageButtons = [...document.querySelectorAll('#choose-preview, #replace-image')];
const sampleButton = document.querySelector('#use-sample');
const sampleImage = document.querySelector('#sample-image');
const viewModes = [...document.querySelectorAll('input[name="preview-mode"]')];
const compositionButton = document.querySelector('#toggle-composition');
const compositionHint = document.querySelector('#composition-hint');
const previews = document.querySelector('#previews');
const editor = document.querySelector('#editor');
const editorTabs = [...document.querySelectorAll('#editor-tabs [role="tab"]')];
const imageMessage = document.querySelector('#image-message');
const fitInput = document.querySelector('#fit');
const orientationInput = document.querySelector('#orientation');
const ditherInput = document.querySelector('#dither');
const ditherStrengthInput = document.querySelector('#dither-strength');
const zoomInput = document.querySelector('#zoom');
const rotationInput = document.querySelector('#rotation');
const rotateLeftButton = document.querySelector('#rotate-left');
const rotateRightButton = document.querySelector('#rotate-right');
const resetButton = document.querySelector('#reset');
const brightnessInput = document.querySelector('#brightness');
const contrastInput = document.querySelector('#contrast');
const saturationInput = document.querySelector('#saturation');
const sliderFields = [zoomInput, rotationInput, brightnessInput, contrastInput, saturationInput, ditherStrengthInput]
	.map(range => [range, document.getElementById(range.id + '-value')]);
const resetTonesButton = document.querySelector('#reset-tones');
const confirmButton = document.querySelector('#confirm');
const transferTestButton = document.querySelector('#transfer-test');
const retryButton = document.querySelector('#retry');
const originalCanvas = document.querySelector('#original');
const previewCanvas = document.querySelector('#preview');
const panelCanvas = document.createElement('canvas');
panelCanvas.width = PANEL_WIDTH;
panelCanvas.height = PANEL_HEIGHT;
const deviceBadge = document.querySelector('#device-state');
const progress = document.querySelector('#progress');
const fileName = document.querySelector('#filename');
const transferState = document.querySelector('#transfer-state');
const transferDetail = document.querySelector('#transfer-detail');
const errorPanel = document.querySelector('#error-panel');
const timing = document.querySelector('#timing');

let sourceImage = null;
let imageCodes = null;
let connected = false;
let deviceBusy = false;
let processing = false;
let uploading = false;
let pollTimer = null;
let previewTimer = null;
let statusRequest = null;
let previewMilliseconds = 0;
let offsetX = 0;
let offsetY = 0;
const pointers = new Map();
let gesture = null;

for (const canvas of [originalCanvas, previewCanvas]) {
	canvas.width = PANEL_WIDTH;
	canvas.height = PANEL_HEIGHT;
	const context = canvas.getContext('2d');
	context.fillStyle = '#ffffff';
	context.fillRect(0, 0, PANEL_WIDTH, PANEL_HEIGHT);
}

function updateControls() {
	const editing = processing || uploading || pointers.size > 0;
	fileInput.disabled = editing;
	sampleButton.disabled = editing;
	for (const button of imageButtons) {
		button.disabled = editing;
	}
	compositionButton.disabled = sourceImage === null || editing;
	for (const control of [orientationInput, fitInput, ditherInput, zoomInput, rotationInput, rotateLeftButton,
		rotateRightButton, resetButton, brightnessInput, contrastInput, saturationInput, resetTonesButton]) {
		control.disabled = sourceImage === null || editing;
	}
	ditherStrengthInput.disabled = sourceImage === null || editing || ditherInput.checked === false;
	for (const [range, field] of sliderFields) field.disabled = range.disabled;
	confirmButton.disabled = imageCodes === null || connected === false || deviceBusy || editing || statusRequest !== null;
	transferTestButton.disabled = confirmButton.disabled;
	// 后台轮询保持按钮外观稳定，重复查询由 requestStatus 的入口拦截。
	retryButton.disabled = uploading;
}

function showImageMessage(text, error = false) {
	imageMessage.textContent = text;
	imageMessage.hidden = text.length === 0;
	imageMessage.classList.toggle('error', error);
}

// 切换显示方式不重新量化，两张画布始终来自同一次构图。
function setPreviewMode(mode) {
	previews.dataset.view = mode;
	for (const option of viewModes) {
		option.checked = option.value === mode;
	}
	if (mode === 'preview') {
		setCompositionMode(false);
	}
}

function setCompositionMode(active) {
	originalCanvas.classList.toggle('composing', active);
	compositionButton.setAttribute('aria-pressed', String(active));
	if (active) {
		compositionButton.textContent = '完成移动';
		originalCanvas.tabIndex = 0;
	} else {
		compositionButton.textContent = '移动原图';
		originalCanvas.removeAttribute('tabindex');
	}
	compositionHint.hidden = !active;
}

function setTransferState(label, kind, detail) {
	transferState.textContent = label;
	transferState.dataset.kind = kind;
	transferDetail.textContent = detail;
}

function clearError() {
	errorPanel.hidden = true;
}

// 设备错误独立显示，调整图片时的预览提示不会覆盖错误原因。
function showTransferError(title, detail, code) {
	setTransferState(title, 'error', '请查看下方错误详情。');
	document.querySelector('#error-title').textContent = title;
	document.querySelector('#error-detail').textContent = detail;
	document.querySelector('#error-code').textContent = `错误码：${code}`;
	errorPanel.hidden = false;
	progress.hidden = true;
}

function setConnected(value) {
	connected = value;
	deviceBadge.classList.toggle('offline', value === false);
	if (value === true) {
		deviceBadge.textContent = '设备已连接';
	} else {
		deviceBadge.textContent = '连接已中断';
	}
}

// 计算当前角度下 100% 缩放对应的自动适配尺寸，供绘图和双指手势共用。
function getFitScale(angle) {
	const width = sourceImage.naturalWidth;
	const height = sourceImage.naturalHeight;
	const cosine = Math.abs(Math.cos(angle));
	const sine = Math.abs(Math.sin(angle));
	let scale = Math.min(originalCanvas.width / (width * cosine + height * sine),
		originalCanvas.height / (width * sine + height * cosine));
	if (fitInput.value === 'cover') {
		// 将屏幕四角反向旋转到原图坐标，保证居中填满时不露出白角。
		scale = Math.max((originalCanvas.width * cosine + originalCanvas.height * sine) / width,
			(originalCanvas.width * sine + originalCanvas.height * cosine) / height);
	}
	return scale;
}

// 在固定屏幕画布上组合移动、缩放和旋转，超出画布的部分自动裁切。
function renderComposition() {
	const context = originalCanvas.getContext('2d', {willReadFrequently: true});
	context.clearRect(0, 0, originalCanvas.width, originalCanvas.height);
	const angle = Number(rotationInput.value) * Math.PI / 180;
	const scale = getFitScale(angle) * Number(zoomInput.value) / 100;
	context.save();
	context.translate(originalCanvas.width / 2 + offsetX, originalCanvas.height / 2 + offsetY);
	context.rotate(angle);
	context.scale(scale, scale);
	context.drawImage(sourceImage, -sourceImage.naturalWidth / 2, -sourceImage.naturalHeight / 2);
	context.restore();
	if (Number(brightnessInput.value) !== 0 || Number(contrastInput.value) !== 100 ||
		Number(saturationInput.value) !== 100) {
		const input = context.getImageData(0, 0, originalCanvas.width, originalCanvas.height);
		adjustPixels(input.data, Number(brightnessInput.value), Number(contrastInput.value), Number(saturationInput.value));
		context.putImageData(input, 0, 0);
	}
	// 最后补白底，色彩调整不会把画布留白也改成灰色。
	context.save();
	context.globalCompositeOperation = 'destination-over';
	context.fillStyle = '#ffffff';
	context.fillRect(0, 0, originalCanvas.width, originalCanvas.height);
	context.restore();
	for (const [range, field] of sliderFields) {
		if (document.activeElement !== field) field.value = range.value;
	}
}

// 只在网页上混合相邻墨点，减轻六色画布缩放时出现的网纹。
function softenPreview(pixels) {
	const rowBytes = PANEL_WIDTH * 4;
	const horizontal = new Uint16Array(pixels.length);

	// 对横向和纵向各使用一次 [1, 4, 6, 4, 1] 加权，边缘重复最外侧像素。
	for (let y = 0; y < PANEL_HEIGHT; y++) {
		const row = y * rowBytes;
		for (let x = 0; x < PANEL_WIDTH; x++) {
			const center = row + x * 4;
			const leftOuter = row + Math.max(0, x - 2) * 4;
			const leftInner = row + Math.max(0, x - 1) * 4;
			const rightInner = row + Math.min(PANEL_WIDTH - 1, x + 1) * 4;
			const rightOuter = row + Math.min(PANEL_WIDTH - 1, x + 2) * 4;
			for (let channel = 0; channel < 3; channel++) {
				horizontal[center + channel] = pixels[leftOuter + channel] +
					4 * pixels[leftInner + channel] + 6 * pixels[center + channel] +
					4 * pixels[rightInner + channel] + pixels[rightOuter + channel];
			}
		}
	}
	for (let y = 0; y < PANEL_HEIGHT; y++) {
		const row = y * rowBytes;
		const topOuter = Math.max(0, y - 2) * rowBytes;
		const topInner = Math.max(0, y - 1) * rowBytes;
		const bottomInner = Math.min(PANEL_HEIGHT - 1, y + 1) * rowBytes;
		const bottomOuter = Math.min(PANEL_HEIGHT - 1, y + 2) * rowBytes;
		for (let x = 0; x < rowBytes; x += 4) {
			for (let channel = 0; channel < 3; channel++) {
				const offset = x + channel;
				pixels[row + offset] = (horizontal[topOuter + offset] +
					4 * horizontal[topInner + offset] + 6 * horizontal[row + offset] +
					4 * horizontal[bottomInner + offset] + horizontal[bottomOuter + offset]) / 256;
			}
		}
	}
}

// 网页绘制混合后的预览，上传直接打包六色量化生成的原生墨色码。
function renderPreview() {
	const started = performance.now();
	clearTimeout(previewTimer);
	renderComposition();
	const portrait = orientationInput.value === 'portrait';
	let context = originalCanvas.getContext('2d');
	if (portrait) {
		// 相框顺时针竖放：先把构图逆时针还原到面板行列，再按原有顺序量化和打包。
		context = panelCanvas.getContext('2d', {willReadFrequently: true});
		context.save();
		context.setTransform(0, -1, 1, 0, 0, PANEL_HEIGHT);
		context.drawImage(originalCanvas, 0, 0);
		context.restore();
	}
	const input = context.getImageData(0, 0, PANEL_WIDTH, PANEL_HEIGHT);
	const strength = Number(ditherStrengthInput.value) / 100;
	const result = quantizePixels(input.data, ditherInput.checked, strength);
	if (ditherInput.checked && strength > 0) {
		softenPreview(result.preview);
	}
	const output = previewCanvas.getContext('2d');
	const pixels = new ImageData(result.preview, PANEL_WIDTH, PANEL_HEIGHT);
	if (portrait) {
		context.putImageData(pixels, 0, 0);
		output.save();
		output.setTransform(0, 1, -1, 0, PANEL_HEIGHT, 0);
		output.drawImage(panelCanvas, 0, 0);
		output.restore();
	} else {
		output.putImageData(pixels, 0, 0);
	}
	imageCodes = result.codes;
	previewMilliseconds = performance.now() - started;
	previews.classList.add('has-image');
	editor.hidden = false;
	updateControls();
}

// 拖动时即时更新原图，停顿后再量化六色，避免每次指针移动都执行整帧抖动。
function schedulePreview() {
	renderComposition();
	imageCodes = null;
	updateControls();
	clearTimeout(previewTimer);
	previewTimer = setTimeout(() => {
		renderPreview();
		showImageMessage('');
	}, 120);
}

function resetTransform() {
	offsetX = 0;
	offsetY = 0;
	zoomInput.value = 100;
	rotationInput.value = 0;
}

function resetTones() {
	brightnessInput.value = 0;
	contrastInput.value = 100;
	saturationInput.value = 100;
	ditherStrengthInput.value = 100;
}

for (const button of imageButtons) {
	button.addEventListener('click', () => fileInput.click());
}
for (const option of viewModes) {
	option.addEventListener('change', () => setPreviewMode(option.value));
}

compositionButton.addEventListener('click', () => {
	const active = originalCanvas.classList.contains('composing') === false;
	if (active && previews.dataset.view === 'preview') {
		setPreviewMode('original');
	}
	setCompositionMode(active);
	if (active) {
		originalCanvas.focus();
	} else if (previews.dataset.view === 'original') {
		setPreviewMode('preview');
	}
});

// 方向键给拖动提供等效的键盘操作。
originalCanvas.addEventListener('keydown', event => {
	const moves = {ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1]};
	const direction = moves[event.key];
	if (direction === undefined || originalCanvas.classList.contains('composing') === false) {
		return;
	}
	event.preventDefault();
	let step = 5;
	if (event.shiftKey) {
		step = 20;
	}
	offsetX += direction[0] * step;
	offsetY += direction[1] * step;
	schedulePreview();
});

function selectEditorTab(selectedTab) {
	for (const tab of editorTabs) {
		const selected = tab === selectedTab;
		tab.setAttribute('aria-selected', selected);
		tab.tabIndex = selected ? 0 : -1;
		document.getElementById(tab.getAttribute('aria-controls')).hidden = !selected;
	}
}

for (const tab of editorTabs) {
	tab.addEventListener('click', () => selectEditorTab(tab));
	tab.addEventListener('keydown', event => {
		const targets = {
			ArrowLeft: editorTabs.find(other => other !== tab),
			ArrowRight: editorTabs.find(other => other !== tab),
			Home: editorTabs[0],
			End: editorTabs[editorTabs.length - 1]
		};
		const selectedTab = targets[event.key];
		if (selectedTab) {
			event.preventDefault();
			selectEditorTab(selectedTab);
			selectedTab.focus();
		}
	});
}

function decodeImage(url) {
	return new Promise((resolve, reject) => {
		const image = new Image();
		image.onload = () => resolve(image);
		image.onerror = reject;
		image.src = url;
	});
}

// 对象 URL 解码失败时，读取文件内容并按实际 PNG 或 JPEG 文件头修正类型。
async function loadSelectedImage(file) {
	if (file.size === 0) {
		throw new Error('读图失败。选中的文件是空的，请选择保存在手机上的原图。');
	}
	let url;
	try {
		url = URL.createObjectURL(file);
		return await decodeImage(url);
	} catch {
		// 文件选择器提供的类型可能缺失或标错，留给下面的读取流程判断。
	} finally {
		if (url) {
			URL.revokeObjectURL(url);
		}
	}

	const dataUrl = await new Promise((resolve, reject) => {
		const reader = new FileReader();
		const fail = () => reject(new Error('读图失败。浏览器未能读取文件内容，请先把原图保存到手机本地再选择。'));
		reader.onload = () => resolve(reader.result);
		reader.onerror = fail;
		reader.onabort = fail;
		try {
			reader.readAsDataURL(file);
		} catch {
			fail();
		}
	});
	const start = dataUrl.indexOf(',') + 1;
	const header = atob(dataUrl.slice(start, start + 12));
	let format;
	if (header.startsWith('\x89PNG\r\n\x1a\n')) {
		format = 'png';
	} else if (header.startsWith('\xff\xd8\xff')) {
		format = 'jpeg';
	}
	try {
		const imageUrl = format ? `data:image/${format};base64,${dataUrl.slice(start)}` : dataUrl;
		return await decodeImage(imageUrl);
	} catch {
		const label = format ? ` ${format.toUpperCase()} 图片` : '图片';
		throw new Error(`读图失败。文件已读取，但浏览器无法解码这张${label}。请在相册中打开后重新导出。`);
	}
}

async function selectImage(file) {
	if (!file) {
		return;
	}
	processing = true;
	clearTimeout(previewTimer);
	setPreviewMode('preview');
	resetTransform();
	resetTones();
	sourceImage = null;
	imageCodes = null;
	previews.classList.remove('has-image');
	editor.hidden = true;
	fileName.textContent = file.name;
	fileName.hidden = false;
	updateControls();
	showImageMessage('正在读取图片…');
	try {
		sourceImage = await loadSelectedImage(file);
		showImageMessage('正在生成六色预览…');
		renderPreview();
		showImageMessage('');
		viewModes[0].focus();
	} catch (error) {
		if (sourceImage === null) {
			showImageMessage(error.message || '读图失败。请选择保存在手机上的原图重试。', true);
		} else {
			showImageMessage('生成六色预览失败。可尝试缩小图片尺寸后重新选择。', true);
		}
		sourceImage = null;
		imageCodes = null;
	} finally {
		// 读取和预览期间保留文件选择，完成后清空以便重试同一文件。
		fileInput.value = '';
		processing = false;
		updateControls();
	}
}

fileInput.addEventListener('change', () => selectImage(fileInput.files[0]));
sampleButton.addEventListener('click', () => {
	const url = sampleImage.dataset.src;
	const bytes = Uint8Array.from(atob(url.slice(url.indexOf(',') + 1)), character => character.charCodeAt(0));
	selectImage(new File([bytes], '幻想庭院.webp', {type: 'image/webp'}));
});

orientationInput.addEventListener('change', () => {
	const portrait = orientationInput.value === 'portrait';
	for (const canvas of [originalCanvas, previewCanvas]) {
		canvas.width = portrait ? PANEL_HEIGHT : PANEL_WIDTH;
		canvas.height = portrait ? PANEL_WIDTH : PANEL_HEIGHT;
	}
	previews.dataset.orientation = orientationInput.value;
	document.getElementById('display-size').textContent = `${originalCanvas.width} × ${originalCanvas.height} 像素`;
	offsetX = 0;
	offsetY = 0;
	renderPreview();
});

for (const control of [fitInput, ditherInput]) {
	control.addEventListener('change', () => {
		if (sourceImage !== null) {
			renderPreview();
			showImageMessage('');
		}
	});
}

for (const [range, field] of sliderFields) {
	range.addEventListener('input', schedulePreview);
	// 输入中允许暂时留空、键入负号或小数点，有效值立即更新预览。
	field.addEventListener('input', () => {
		if (field.value !== '' && field.validity.valid && field.valueAsNumber !== range.valueAsNumber) {
			range.value = field.value;
			schedulePreview();
		}
	});
	field.addEventListener('blur', () => {
		const previous = range.value;
		// 滑杆负责上下限及步长取整，空输入恢复当前值。
		if (Number.isFinite(field.valueAsNumber)) range.value = field.value;
		field.value = range.value;
		if (range.value !== previous) schedulePreview();
	});
	field.addEventListener('keydown', event => {
		if (event.key === 'Enter') {
			event.preventDefault();
			field.blur();
		}
	});
}

resetTonesButton.addEventListener('click', () => {
	resetTones();
	renderPreview();
	showImageMessage('已重置亮度、对比度、饱和度和抖动强度，点击确认后才会上传。');
});

function normalizeAngle(angle) {
	angle %= 360;
	if (angle > 180) {
		angle -= 360;
	} else if (angle < -180) {
		angle += 360;
	}
	return angle;
}

for (const [button, delta] of [[rotateLeftButton, -90], [rotateRightButton, 90]]) {
	button.addEventListener('click', () => {
		rotationInput.value = normalizeAngle(Number(rotationInput.value) + delta);
		schedulePreview();
	});
}

resetButton.addEventListener('click', () => {
	resetTransform();
	renderPreview();
	showImageMessage('已重置图片位置、缩放和旋转，点击确认后才会上传。');
});

// 指针换算为屏幕像素，单指和双指使用同一组坐标。
function pointerPosition(event) {
	const bounds = originalCanvas.getBoundingClientRect();
	return {x: (event.clientX - bounds.left) * originalCanvas.width / bounds.width,
		y: (event.clientY - bounds.top) * originalCanvas.height / bounds.height};
}

// 增减手指时重新记录基准；双指中点下的图片位置保持不变。
function beginGesture() {
	const points = [...pointers.values()];
	let center = points[0];
	let distance = 1;
	let lineAngle = 0;
	if (points.length === 2) {
		center = {x: (points[0].x + points[1].x) / 2, y: (points[0].y + points[1].y) / 2};
		distance = Math.max(1, Math.hypot(points[1].x - points[0].x, points[1].y - points[0].y));
		lineAngle = Math.atan2(points[1].y - points[0].y, points[1].x - points[0].x);
	}
	const imageAngle = Number(rotationInput.value) * Math.PI / 180;
	gesture = {anchorX: center.x - originalCanvas.width / 2 - offsetX,
		anchorY: center.y - originalCanvas.height / 2 - offsetY, distance, lineAngle, delta: 0, imageAngle,
		scale: getFitScale(imageAngle) * Number(zoomInput.value) / 100};
	updateControls();
}

originalCanvas.addEventListener('pointerdown', event => {
	if (!originalCanvas.classList.contains('composing') || processing || uploading ||
		event.button !== 0 || pointers.size >= 2) {
		return;
	}
	pointers.set(event.pointerId, pointerPosition(event));
	originalCanvas.setPointerCapture(event.pointerId);
	originalCanvas.classList.add('dragging');
	beginGesture();
});

originalCanvas.addEventListener('pointermove', event => {
	if (pointers.has(event.pointerId) === false) {
		return;
	}
	pointers.set(event.pointerId, pointerPosition(event));
	const points = [...pointers.values()];
	let center = points[0];
	if (points.length === 2) {
		center = {x: (points[0].x + points[1].x) / 2, y: (points[0].y + points[1].y) / 2};
		const lineAngle = Math.atan2(points[1].y - points[0].y, points[1].x - points[0].x);
		const delta = lineAngle - gesture.lineAngle;
		gesture.delta += Math.atan2(Math.sin(delta), Math.cos(delta));
		gesture.lineAngle = lineAngle;
		rotationInput.value = normalizeAngle((gesture.imageAngle + gesture.delta) * 180 / Math.PI);
		const angle = Number(rotationInput.value) * Math.PI / 180;
		const distance = Math.hypot(points[1].x - points[0].x, points[1].y - points[0].y);
		zoomInput.value = gesture.scale * distance / gesture.distance / getFitScale(angle) * 100;
	}
	const angle = Number(rotationInput.value) * Math.PI / 180;
	const delta = angle - gesture.imageAngle;
	const ratio = getFitScale(angle) * Number(zoomInput.value) / 100 / gesture.scale;
	offsetX = center.x - originalCanvas.width / 2 -
		(gesture.anchorX * Math.cos(delta) - gesture.anchorY * Math.sin(delta)) * ratio;
	offsetY = center.y - originalCanvas.height / 2 -
		(gesture.anchorX * Math.sin(delta) + gesture.anchorY * Math.cos(delta)) * ratio;
	schedulePreview();
});

for (const eventName of ['pointerup', 'pointercancel', 'lostpointercapture']) {
	originalCanvas.addEventListener(eventName, event => {
		if (pointers.has(event.pointerId) === false) {
			return;
		}
		pointers.delete(event.pointerId);
		if (pointers.size > 0) {
			beginGesture();
			return;
		}
		gesture = null;
		originalCanvas.classList.remove('dragging');
		renderPreview();
		showImageMessage('');
	});
}

originalCanvas.addEventListener('wheel', event => {
	if (!originalCanvas.classList.contains('composing') || processing || uploading) {
		return;
	}
	event.preventDefault();
	zoomInput.value = Math.round(Number(zoomInput.value) * Math.exp(-event.deltaY * 0.0015));
	schedulePreview();
}, {passive: false});

async function requestStatus() {
	clearTimeout(pollTimer);
	if (uploading || statusRequest !== null) {
		return;
	}
	const controller = new AbortController();
	statusRequest = controller;
	const timeout = setTimeout(() => controller.abort(), 8000);
	let errorCode = 'NETWORK_ERROR';
	updateControls();
	try {
		const response = await fetch('/api/status', {cache: 'no-store', signal: controller.signal});
		if (!response.ok) {
			errorCode = `HTTP_${response.status}`;
			throw new Error('状态请求失败');
		}
		errorCode = 'INVALID_STATUS';
		const status = await response.json();
		setConnected(true);
		clearError();
		deviceBusy = status.state === 'receiving' || status.state === 'queued' || status.state === 'refreshing';
		if (deviceBusy === true) {
			progress.hidden = false;
			if (status.state === 'refreshing') {
				setTransferState('刷图中', 'busy', '图片已保存，屏幕刷新通常需要几十秒，请保持供电。');
				progress.removeAttribute('value');
			} else if (status.state === 'receiving') {
				const percent = Math.round(status.received * 100 / status.total);
				setTransferState('传输中', 'busy', `设备已接收 ${percent}%，正在传输并保存图片。`);
				progress.value = percent;
			} else {
				setTransferState('等待刷图', 'busy', '图片已保存，正在等待刷图任务开始。');
				progress.removeAttribute('value');
			}
			pollTimer = setTimeout(requestStatus, 1000);
		} else {
			progress.hidden = true;
			if (status.state === 'done') {
				setTransferState('已完成', 'success', '图片已保存，屏幕刷新完成，可以继续上传。');
			} else if (status.state === 'error') {
				const operations = {init: '存储初始化', screen: '屏幕检测', receive: '图片传输', storage: '图片保存', refresh: '屏幕刷图'};
				const operation = operations[status.error_stage] || '设备处理';
				let title = `${operation}失败`;
				let detail = '请查看设备日志，排查后重新上传。';
				if (status.error_stage === 'screen') {
					detail = '开机时未检测到屏幕回应。请检查屏幕供电、BUSY 接线和排线。';
				} else if (status.error === 'ESP_ERR_TIMEOUT') {
					title = `${operation}超时`;
					if (status.error_stage === 'refresh') {
						detail = '屏幕 BUSY 等待超过 60 秒。请检查屏幕供电、BUSY 接线与接口方向，排查后重新上传。';
					} else {
						detail = '设备操作等待超时。请检查热点连接和供电，排查后重新上传。';
					}
				}
				if (status.stored === true) {
					detail = `图片已保存。${detail}`;
				}
				showTransferError(title, detail, status.error);
			} else {
				setTransferState('等待上传', 'idle', '');
			}
		}
	} catch (error) {
		setConnected(false);
		if (error.name === 'AbortError') {
			showTransferError('状态查询超时', '8 秒内未收到设备状态，暂时无法确认刷图结果。请保持供电，确认热点连接后点击“重试连接”。', 'STATUS_TIMEOUT');
		} else {
			showTransferError('状态查询失败', '无法读取设备状态，暂时无法确认刷图结果。请确认仍连接设备热点，再点击“重试连接”。', errorCode);
		}
	} finally {
		clearTimeout(timeout);
		statusRequest = null;
		updateControls();
	}
}

// 测速与正常上传使用同一份无损编码数据，仅切换接收端的处理路径。
function sendImage(testOnly) {
	setCompositionMode(false);
	const encoded = encodeFrame(packFrame(imageCodes));
	const payload = encoded.payload;
	const started = performance.now();
	timing.textContent = `预览处理 ${Math.round(previewMilliseconds)}ms，本次传输 ${(payload.length / 1024).toFixed(1)} KiB。`;
	clearTimeout(pollTimer);
	uploading = true;
	clearError();
	if (testOnly === true) {
		setTransferState('传输测速中', 'busy', '发送同一份数据，仅测接收速度。');
	} else {
		setTransferState('传输中', 'busy', '正在向设备传输图片。');
	}
	updateControls();
	progress.hidden = false;
	progress.value = 0;
	const request = new XMLHttpRequest();
	if (testOnly === true) {
		request.open('POST', '/api/transfer-test');
	} else {
		request.open('POST', '/api/image');
	}
	request.setRequestHeader('Content-Type', encoded.type);
	request.responseType = 'json';
	request.timeout = 60000;
	let dataSent = false;
	const waitingForSave = () => {
		dataSent = true;
		progress.removeAttribute('value');
		if (testOnly === true) {
			setTransferState('等待测速结果', 'busy', '数据已发送，等待设备接收统计。');
		} else {
			setTransferState('保存中', 'busy', '数据已发送，等待设备确认写入图片分区。');
		}
	};
	request.upload.onload = waitingForSave;
	request.upload.onprogress = event => {
		if (event.lengthComputable === true) {
			const percent = Math.round(event.loaded * 100 / payload.length);
			progress.value = percent;
			setTransferState('传输中', 'busy', `${percent}% · 已发送 ${(event.loaded / 1024).toFixed(1)} / ${(payload.length / 1024).toFixed(1)} KiB`);
			if (event.loaded === payload.length) {
				waitingForSave();
			}
		}
	};
	request.onload = () => {
		uploading = false;
		if ((testOnly === false && request.status === 202) || (testOnly === true && request.status === 200)) {
			const seconds = (performance.now() - started) / 1000;
			if (testOnly === true) {
				timing.textContent = `传输测速 ${(payload.length / 1024).toFixed(1)} KiB，共 ${seconds.toFixed(2)} 秒。`;
			} else {
				timing.textContent = `传输 ${(payload.length / 1024).toFixed(1)} / ${(FRAME_BYTES / 1024).toFixed(1)} KiB，上传与保存共 ${seconds.toFixed(2)} 秒。`;
			}
			if (request.response && Number.isFinite(request.response.erase_ms) && Number.isFinite(request.response.write_ms)) {
				timing.textContent += ` 设备接收 ${request.response.receive_ms}ms，擦除 ${request.response.erase_ms}ms，写入 ${request.response.write_ms}ms。`;
				if (request.response.receive_ms > 0) {
					const speed = payload.length * 1000 / request.response.receive_ms / 1024;
					timing.textContent += ` 接收速度 ${speed.toFixed(1)} KiB/s。`;
				}
				if (Number.isFinite(request.response.max_wait_ms)) {
					timing.textContent += ` 收包 ${request.response.recv_calls} 次，最长等待 ${request.response.max_wait_ms}ms，慢收包 ${request.response.slow_recvs} 次。`;
				}
				if (Number.isFinite(request.response.rssi)) {
					timing.textContent += ` 信号 ${request.response.rssi}dBm。`;
				}
				if (Number.isFinite(request.response.tcp_timer_ms)) {
					timing.textContent += ` TCP 周期 ${request.response.tcp_timer_ms}ms。`;
				}
			}
			if (testOnly === true) {
				progress.hidden = true;
				setTransferState('测速完成', 'success', '仅接收数据，图片分区和屏幕未更新。');
			} else {
				deviceBusy = true;
				setTransferState('等待刷图', 'busy', '图片已保存，正在等待刷图任务开始。');
				requestStatus();
			}
		} else {
			let text = '上传失败，请重试。';
			if (request.response && request.response.message) {
				text = request.response.message;
			}
			const titles = {400: '图片数据错误', 408: '图片传输超时', 409: '设备忙', 500: '图片保存失败', 503: '图片存储未就绪'};
			showTransferError(titles[request.status] || '上传失败', text, `HTTP_${request.status}`);
			if (request.status === 409) {
				requestStatus();
			}
		}
		updateControls();
	};
	request.onerror = () => {
		uploading = false;
		setConnected(false);
		showTransferError('传输连接中断', '上传连接中断，无法确认图片是否完整保存。请确认热点连接，再点击“重试连接”查询设备结果。', 'NETWORK_ERROR');
		updateControls();
	};
	request.ontimeout = () => {
		uploading = false;
		setConnected(false);
		let title = '图片传输超时';
		if (dataSent === true) {
			title = '图片保存响应超时';
			if (testOnly === true) {
				title = '测速响应超时';
			}
		}
		showTransferError(title, '上传请求超过 60 秒，无法确认设备处理结果。请保持供电，点击“重试连接”查询结果后再决定是否重传。', 'UPLOAD_TIMEOUT');
		updateControls();
	};
	request.send(payload);
}

confirmButton.addEventListener('click', () => sendImage(false));
transferTestButton.addEventListener('click', () => sendImage(true));

retryButton.addEventListener('click', () => {
	if (uploading === false) {
		requestStatus();
	}
});

updateControls();
requestStatus();
