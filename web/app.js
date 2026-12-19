import {PANEL_WIDTH, PANEL_HEIGHT, adjustPixels, denoisePortraitChroma, quantizePixels, packFrame, unpackFrame, encodeFrame} from './image.js';

const fileInput = document.querySelector('#file');
const imageButtons = [...document.querySelectorAll('#choose-preview, #replace-image')];
const viewModes = [...document.querySelectorAll('input[name="preview-mode"]')];
const compositionButton = document.querySelector('#toggle-composition');
const compositionHint = document.querySelector('#composition-hint');
const previews = document.querySelector('#previews');
const editor = document.querySelector('#editor');
const editorTabs = [...document.querySelectorAll('#editor-tabs [role="tab"]')];
const imageMessage = document.querySelector('#image-message');
const fitInput = document.querySelector('#fit');
const orientationInput = document.querySelector('#orientation');
const portraitToneInput = document.querySelector('#portrait-tone');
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
const batteryStatus = document.querySelector('#battery-status');
const progress = document.querySelector('#progress');
const fileName = document.querySelector('#filename');
const transferState = document.querySelector('#transfer-state');
const transferDetail = document.querySelector('#transfer-detail');
const errorPanel = document.querySelector('#error-panel');
const timing = document.querySelector('#timing');
const album = document.querySelector('#album');
const albumBody = document.querySelector('#album-body');
const albumPhoto = document.querySelector('#album-photo');
const albumPreviousButton = document.querySelector('#album-previous');
const albumNextButton = document.querySelector('#album-next');
const albumCount = document.querySelector('#album-count');
const albumStatus = document.querySelector('#album-status');
const albumCurrent = document.querySelector('#album-current');
const albumShowButton = document.querySelector('#album-show');
const albumReloadButton = document.querySelector('#album-retry');
const albumDestination = document.querySelector('#album-destination');
const albumSlot = document.querySelector('#album-slot');
const albumCanvas = document.querySelector('#album-canvas');
const albumPreviewStatus = document.querySelector('#album-preview-status');
const scheduleCard = document.querySelector('#schedule');
const scheduleForm = document.querySelector('#schedule-form');
const scheduleEnabled = document.querySelector('#schedule-enabled');
const shakeEnabled = document.querySelector('#shake-enabled');
const scheduleFields = document.querySelector('#schedule-fields');
const scheduleInterval = document.querySelector('#schedule-interval');
const scheduleHours = document.querySelector('#schedule-hours');
const scheduleMinutes = document.querySelector('#schedule-minutes');
const scheduleOrder = document.querySelector('#schedule-order');
const scheduleStatus = document.querySelector('#schedule-status');
const scheduleHint = document.querySelector('#schedule-hint');
const scheduleRetry = document.querySelector('#schedule-retry');
const scheduleSave = document.querySelector('#schedule-save');

let sourceImage = null;
let imageCodes = null;
let connected = false;
let deviceBusy = false;
let processing = false;
let uploading = false;
let pollTimer = null;
let previewTimer = null;
let statusRequest = null;
let batteryStatusLoaded = false;
let pendingUploadTiming = null;
let albumDirectory = null;
let albumLoading = false;
let albumShowPending = false;
let albumShowing = 0;
let albumPreviewRequest = null;
let scheduleSettings = null;
let scheduleBusy = false;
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
	for (const button of imageButtons) {
		button.disabled = editing;
	}
	compositionButton.disabled = sourceImage === null || editing;
	for (const control of [orientationInput, fitInput, ditherInput, portraitToneInput, zoomInput, rotationInput, rotateLeftButton,
		rotateRightButton, resetButton, brightnessInput, contrastInput, saturationInput, resetTonesButton]) {
		control.disabled = sourceImage === null || editing;
	}
	ditherStrengthInput.disabled = sourceImage === null || editing || ditherInput.checked === false;
	for (const [range, field] of sliderFields) field.disabled = range.disabled;
	const deviceUnavailable = !connected || deviceBusy || statusRequest !== null || albumShowPending || albumShowing !== 0;
	transferTestButton.disabled = imageCodes === null || deviceUnavailable || editing;
	albumDestination.hidden = album.hidden;
	albumSlot.disabled = albumDirectory === null || deviceUnavailable || editing || albumLoading;
	confirmButton.disabled = transferTestButton.disabled ||
		(!album.hidden && (albumSlot.disabled || albumSlot.value === ''));
	albumPhoto.disabled = !connected || uploading || albumLoading || albumBody.hidden;
	albumPreviousButton.disabled = albumNextButton.disabled = albumPhoto.disabled || albumPhoto.options.length < 3;
	albumShowButton.disabled = albumPhoto.value === '' || deviceUnavailable || uploading || albumLoading;
	albumReloadButton.disabled = albumLoading || uploading;
	updateScheduleControls();
	// 后台轮询保持按钮外观稳定，重复查询由 requestStatus 的入口拦截。
	retryButton.disabled = uploading;
}

function setAlbumStatus(text, error = false) {
	albumStatus.textContent = text;
	albumStatus.classList.toggle('error', error);
}

// 按完整 Unicode 字符截取 URI 编码，保证 UTF-8 文件名可读且请求头不超长。
function encodeAlbumName(name) {
	let encoded = '';
	for (const character of name) {
		const part = encodeURIComponent(character);
		if (encoded.length + part.length > 192) {
			break;
		}
		encoded += part;
	}
	return encoded;
}

function albumPhotoName(encodedName, slot) {
	try {
		return decodeURIComponent(encodedName) || `图片 ${slot}`;
	} catch {
		return `图片 ${slot}`;
	}
}

// 目录和图片响应分别解码，超时覆盖整个响应体。
async function fetchAlbum(path, {method = 'GET', raw = false, revision, controller = new AbortController()} = {}) {
	const timeout = setTimeout(() => controller.abort(), raw ? 20000 : 8000);
	try {
		const headers = revision === undefined ? {} : {'X-Album-Revision': String(revision)};
		const response = await fetch(path, {method, headers, cache: 'no-store', signal: controller.signal});
		if (!response.ok) {
			const body = await response.json().catch(() => null);
			const error = new Error(body?.message || `请求失败（HTTP ${response.status}）`);
			error.code = body?.code;
			throw error;
		}
		if (raw) {
			return new Uint8Array(await response.arrayBuffer());
		}
		return await response.json();
	} finally {
		clearTimeout(timeout);
	}
}

function updateScheduleControls() {
	const unavailable = !connected || scheduleBusy || uploading || scheduleSettings === null;
	scheduleEnabled.disabled = unavailable;
	shakeEnabled.disabled = unavailable;
	scheduleFields.hidden = !scheduleEnabled.checked && !shakeEnabled.checked;
	scheduleFields.disabled = unavailable || scheduleFields.hidden;
	scheduleInterval.hidden = !scheduleEnabled.checked;
	scheduleHours.disabled = scheduleInterval.hidden;
	scheduleMinutes.disabled = scheduleInterval.hidden;
	scheduleHint.hidden = !shakeEnabled.checked;
	scheduleRetry.disabled = !connected || scheduleBusy || uploading;
	scheduleSave.disabled = unavailable;
}

function setScheduleStatus(text, error = false) {
	scheduleStatus.textContent = text;
	scheduleStatus.classList.toggle('error', error);
}

async function loadSchedule() {
	if (scheduleBusy || scheduleCard.hidden) return;
	scheduleBusy = true;
	scheduleRetry.hidden = true;
	setScheduleStatus('正在读取换图设置…');
	updateScheduleControls();
	try {
		scheduleSettings = await fetchAlbum('/api/album/schedule');
		scheduleEnabled.checked = scheduleSettings.enabled;
		shakeEnabled.checked = scheduleSettings.shakeEnabled ?? true;
		scheduleHours.value = Math.floor(scheduleSettings.minutes / 60);
		scheduleMinutes.value = scheduleSettings.minutes % 60;
		scheduleOrder.value = scheduleSettings.random ? 'random' : 'sequence';
		setScheduleStatus('');
	} catch {
		setScheduleStatus('暂时无法读取换图设置。', true);
		scheduleRetry.hidden = false;
	} finally {
		scheduleBusy = false;
		updateScheduleControls();
	}
}

for (const toggle of [scheduleEnabled, shakeEnabled]) {
	toggle.addEventListener('change', () => {
		setScheduleStatus('');
		updateScheduleControls();
	});
}
scheduleRetry.addEventListener('click', loadSchedule);
scheduleForm.addEventListener('submit', async event => {
	event.preventDefault();
	if (scheduleSave.disabled) return;
	const enabled = scheduleEnabled.checked;
	const shake = shakeEnabled.checked;
	const minutes = enabled ? scheduleHours.valueAsNumber * 60 + scheduleMinutes.valueAsNumber : scheduleSettings.minutes;
	let random = scheduleSettings.random;
	if (enabled === true || shake === true) {
		random = scheduleOrder.value === 'random';
	}
	if (enabled && minutes < 1) {
		setScheduleStatus('换图间隔至少为 1 分钟。', true);
		scheduleMinutes.focus();
		return;
	}
	const query = new URLSearchParams({enabled: Number(enabled), minutes, random: Number(random), shakeEnabled: Number(shake)});
	scheduleBusy = true;
	setScheduleStatus('正在保存…');
	updateScheduleControls();
	try {
		await fetchAlbum(`/api/album/schedule?${query}`, {method: 'POST'});
		scheduleSettings = {enabled, minutes, random, shakeEnabled: shake};
		setScheduleStatus('换图设置已保存。');
	} catch (error) {
		setScheduleStatus(error.message, true);
	} finally {
		scheduleBusy = false;
		updateScheduleControls();
	}
});

function renderAlbum(destination) {
	const slots = albumDirectory?.slots || [];
	const shown = albumDirectory?.shown || 0;
	const selected = Number(albumPhoto.value);
	const photos = [new Option('请选择照片', '')];
	const destinations = [new Option('请选择图片编号', '')];
	let firstEmpty = 0;

	for (const [index, photo] of slots.entries()) {
		const slot = index + 1;
		destinations.push(new Option(`图片 ${slot} · ${photo ? '已存' : '空'}`, slot));
		if (!photo) {
			if (firstEmpty === 0) firstEmpty = slot;
			continue;
		}
		const label = photo.name === `图片 ${slot}` ? photo.name : `图片 ${slot} · ${photo.name}`;
		photos.push(new Option(label, slot));
	}
	albumBody.hidden = photos.length === 1;
	albumPhoto.replaceChildren(...photos);
	albumPhoto.value = slots[selected - 1] ? selected : '';
	albumCurrent.textContent = shown ? `当前显示 · 图片 ${shown}` : '';
	albumCount.textContent = slots.length > 0 ? `${photos.length - 1} / ${slots.length}` : '';
	albumSlot.replaceChildren(...destinations);
	if (destination > 0 && destination <= slots.length) {
		albumSlot.value = destination;
	} else if (firstEmpty !== 0) {
		albumSlot.value = firstEmpty;
	}
}

async function loadAlbum({nextSlot = false, message = '', error = false, refreshPreview = false} = {}) {
	if (album.hidden || albumLoading) {
		return;
	}
	albumLoading = true;
	albumReloadButton.hidden = true;
	if (albumDirectory === null) setAlbumStatus('正在读取相册…');
	updateControls();
	const selected = Number(albumPhoto.value);
	const previousRevision = albumDirectory?.slots[selected - 1]?.revision;
	try {
		const directory = await fetchAlbum('/api/album');
		albumDirectory = {
			shown: directory.shown,
			slots: directory.slots.map((photo, index) => photo && {
				name: albumPhotoName(photo.name, index + 1),
				portrait: photo.portrait === 1,
				revision: photo.revision,
			}),
		};
		renderAlbum(nextSlot ? 0 : Number(albumSlot.value));
		if (refreshPreview || previousRevision !== albumDirectory.slots[selected - 1]?.revision) {
			previewAlbumPhoto();
		}
		const empty = albumDirectory.slots.every(photo => photo === null);
		setAlbumStatus(message || (empty ? '相册还是空的。选好照片后，点「存入相册并更新显示」。' : ''), error);
	} catch (problem) {
		albumDirectory = null;
		renderAlbum(0);
		previewAlbumPhoto();
		setAlbumStatus(problem.name === 'AbortError' ? '读取相册超时。' : '暂时无法读取相册。', true);
		albumReloadButton.hidden = false;
	} finally {
		albumLoading = false;
		updateControls();
	}
}

async function previewAlbumPhoto() {
	const slot = Number(albumPhoto.value);
	const photo = albumDirectory?.slots[slot - 1];
	albumPreviewRequest?.abort();
	albumPreviewRequest = null;
	albumCanvas.hidden = true;
	albumPreviewStatus.classList.remove('error');
	updateControls();
	if (!photo) {
		albumPreviewStatus.textContent = '选择照片后预览';
		return;
	}
	const controller = new AbortController();
	albumPreviewRequest = controller;
	albumPreviewStatus.textContent = '正在读取照片…';
	try {
		const payload = await fetchAlbum(`/api/album/image?slot=${slot}`, {raw: true, revision: photo.revision, controller});
		if (controller.signal.aborted) return;
		albumCanvas.width = photo.portrait ? PANEL_HEIGHT : PANEL_WIDTH;
		albumCanvas.height = photo.portrait ? PANEL_WIDTH : PANEL_HEIGHT;
		albumCanvas.dataset.portrait = String(photo.portrait);
		const pixels = unpackFrame(payload, photo.portrait);
		softenPreview(pixels, albumCanvas.width, albumCanvas.height);
		albumCanvas.getContext('2d').putImageData(new ImageData(pixels, albumCanvas.width, albumCanvas.height), 0, 0);
		albumCanvas.hidden = false;
		albumPreviewStatus.textContent = '';
	} catch (error) {
		if (albumPreviewRequest !== controller) return;
		albumPreviewStatus.textContent = error.code === 'SLOT_CHANGED' ? '照片已更新。' :
			error.name === 'AbortError' ? '照片读取超时。' : '暂时无法预览。';
		albumPreviewStatus.classList.add('error');
		albumReloadButton.hidden = false;
	} finally {
		if (albumPreviewRequest === controller) albumPreviewRequest = null;
	}
}

function stepAlbumPhoto(direction) {
	const count = albumPhoto.options.length - 1;
	const current = albumPhoto.selectedIndex - 1;
	if (current < 0) {
		albumPhoto.selectedIndex = direction > 0 ? 1 : count;
	} else {
		albumPhoto.selectedIndex = (current + direction + count) % count + 1;
	}
	previewAlbumPhoto();
}

async function showAlbumPhoto() {
	const slot = Number(albumPhoto.value);
	const revision = albumDirectory.slots[slot - 1].revision;
	albumShowPending = true;
	setAlbumStatus('正在请求刷新相框…');
	updateControls();
	try {
		await fetchAlbum(`/api/image/show?slot=${slot}`, {method: 'POST', revision});
		albumShowing = slot;
		deviceBusy = true;
		setAlbumStatus('正在刷新墨水屏…');
	} catch (error) {
		if (error.code === 'SLOT_CHANGED') {
			loadAlbum({message: '照片已更新，请重新确认要显示的图片。', error: true});
		} else {
			setAlbumStatus('无法确认刷屏请求，请检查设备状态。', true);
		}
	} finally {
		albumShowPending = false;
		requestStatus();
	}
}

albumSlot.addEventListener('change', updateControls);
albumReloadButton.addEventListener('click', () => loadAlbum({refreshPreview: true}));
albumPhoto.addEventListener('change', previewAlbumPhoto);
albumPreviousButton.addEventListener('click', () => stepAlbumPhoto(-1));
albumNextButton.addEventListener('click', () => stepAlbumPhoto(1));
albumShowButton.addEventListener('click', showAlbumPhoto);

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
function softenPreview(pixels, width = PANEL_WIDTH, height = PANEL_HEIGHT) {
	const rowBytes = width * 4;
	const horizontal = new Uint16Array(pixels.length);

	// 对横向和纵向各使用一次 [1, 4, 6, 4, 1] 加权，边缘重复最外侧像素。
	for (let y = 0; y < height; y++) {
		const row = y * rowBytes;
		for (let x = 0; x < width; x++) {
			const center = row + x * 4;
			const leftOuter = row + Math.max(0, x - 2) * 4;
			const leftInner = row + Math.max(0, x - 1) * 4;
			const rightInner = row + Math.min(width - 1, x + 1) * 4;
			const rightOuter = row + Math.min(width - 1, x + 2) * 4;
			for (let channel = 0; channel < 3; channel++) {
				horizontal[center + channel] = pixels[leftOuter + channel] +
					4 * pixels[leftInner + channel] + 6 * pixels[center + channel] +
					4 * pixels[rightInner + channel] + pixels[rightOuter + channel];
			}
		}
	}
	for (let y = 0; y < height; y++) {
		const row = y * rowBytes;
		const topOuter = Math.max(0, y - 2) * rowBytes;
		const topInner = Math.max(0, y - 1) * rowBytes;
		const bottomInner = Math.min(height - 1, y + 1) * rowBytes;
		const bottomOuter = Math.min(height - 1, y + 2) * rowBytes;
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
	let sourcePixels = input.data;
	if (portraitToneInput.checked === true) {
		sourcePixels = denoisePortraitChroma(sourcePixels);
	}
	const result = quantizePixels(sourcePixels, ditherInput.checked, strength, portraitToneInput.checked);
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
	portraitToneInput.checked = false;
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

for (const control of [fitInput, ditherInput, portraitToneInput]) {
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

// 只在本页发起的上传中显示本次耗时。
function showUploadTiming(stats, total, refresh) {
	const rssi = Number.isFinite(stats.rssi) ? stats.rssi + ' dBm' : '—';
	const receive = Number.isFinite(stats.receive_ms) ? stats.receive_ms + ' ms' : '—';
	const erase = Number.isFinite(stats.erase_ms) ? stats.erase_ms + ' ms' : '—';
	timing.textContent = [
		'总耗时：' + total,
		'WiFi 信号强度：' + rssi,
		'屏幕刷新：' + refresh,
		'数据传输：' + receive + ' · 擦除：' + erase
	].join('\n');
}

async function requestStatus(refreshAlbum = false) {
	clearTimeout(pollTimer);
	if (uploading || albumShowPending || statusRequest !== null) {
		return;
	}
	const controller = new AbortController();
	statusRequest = controller;
	const timeout = setTimeout(() => controller.abort(), 8000);
	let errorCode = 'NETWORK_ERROR';
	updateControls();
	try {
		const path = batteryStatusLoaded ? '/api/status' : '/api/status?battery=1';
		const response = await fetch(path, {cache: 'no-store', signal: controller.signal});
		if (!response.ok) {
			errorCode = `HTTP_${response.status}`;
			throw new Error('状态请求失败');
		}
		errorCode = 'INVALID_STATUS';
		const status = await response.json();
		if (!batteryStatusLoaded) {
			batteryStatusLoaded = true;
			if (status.album === true) {
				const percent = status.battery_percent;
				batteryStatus.textContent = Number.isInteger(percent) ? `电量 ${percent}%` : '电量 —';
				batteryStatus.hidden = false;
			}
		}
		const wasConnected = connected;
		const wasBusy = deviceBusy;
		setConnected(true);
		clearError();
		deviceBusy = status.state === 'receiving' || status.state === 'queued' || status.state === 'refreshing';
		album.hidden = status.album !== true;
		scheduleCard.hidden = album.hidden;
		if (!scheduleCard.hidden && scheduleSettings === null && (!wasConnected || refreshAlbum)) {
			loadSchedule();
		}
		confirmButton.textContent = album.hidden ? '更新墨水屏' : '存入相册并更新显示';
		if (!album.hidden) {
			let message = '';
			let error = false;
			const savedAndFinished = !deviceBusy && pendingUploadTiming?.saveSlot > 0;
			const showFinished = albumShowing !== 0 && !deviceBusy;
			if (showFinished) {
				if (status.state === 'done') {
					message = `图片 ${albumShowing} 已显示。`;
				} else {
					message = savedAndFinished
						? `图片 ${albumShowing} 已存入相册，刷屏失败，可在相册中重试。`
						: '刷屏失败，请查看设备状态。';
					error = true;
				}
				setAlbumStatus(message, error);
				albumShowing = 0;
			}
			if (!wasConnected || refreshAlbum || savedAndFinished || showFinished || (wasBusy && !deviceBusy)) {
				loadAlbum({nextSlot: savedAndFinished, message, error});
			}
		}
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
			if (pendingUploadTiming !== null) {
				const {stats, started} = pendingUploadTiming;
				pendingUploadTiming = null;
				if (status.state === 'done') {
					const total = ((performance.now() - started) / 1000).toFixed(1) + ' s';
					const refresh = Number.isFinite(status.refresh_ms) && status.refresh_ms > 0
						? (status.refresh_ms / 1000).toFixed(1) + ' s'
						: '—';
					showUploadTiming(stats, total, refresh);
				} else {
					const refresh = status.state === 'error' ? '失败' : '未确认';
					showUploadTiming(stats, '—', refresh);
				}
			}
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
		if (albumShowing !== 0) {
			albumShowing = 0;
			setAlbumStatus('连接中断，暂时无法确认刷屏结果。', true);
		}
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
	const saveSlot = testOnly || album.hidden ? 0 : Number(albumSlot.value);
	const storedPhoto = albumDirectory?.slots[saveSlot - 1];
	if (storedPhoto && !window.confirm(`替换图片 ${saveSlot}「${storedPhoto.name}」并更新显示？`)) {
		return;
	}
	const started = performance.now();
	setCompositionMode(false);
	const encoded = encodeFrame(packFrame(imageCodes));
	const payload = encoded.payload;
	pendingUploadTiming = null;
	timing.textContent = '';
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
	} else if (saveSlot > 0) {
		request.open('POST', `/api/image?slot=${saveSlot}`);
		request.setRequestHeader('X-Image-Name', encodeAlbumName(fileName.textContent));
		request.setRequestHeader('X-Image-Orientation', orientationInput.value);
		request.setRequestHeader('X-Album-Revision', String(storedPhoto?.revision ?? 0));
		request.setRequestHeader('X-Album-Display', '1');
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
		const expectedStatus = testOnly ? 200 : 202;
		if (request.status === expectedStatus) {
			if (testOnly === true) {
				const seconds = (performance.now() - started) / 1000;
				timing.textContent = '传输测速 ' + (payload.length / 1024).toFixed(1) + ' KiB，共 ' + seconds.toFixed(2) + ' 秒。';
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
				progress.hidden = true;
				setTransferState('测速完成', 'success', '仅接收数据，图片分区和屏幕未更新。');
			} else {
				const stats = request.response || {};
				pendingUploadTiming = {stats, started, saveSlot};
				if (saveSlot > 0) {
					albumShowing = saveSlot;
					setAlbumStatus(`图片 ${saveSlot} 已存入相册，正在更新显示…`);
				}
				showUploadTiming(stats, '计时中…', '进行中…');
				deviceBusy = true;
				setTransferState('等待刷图', 'busy', '图片已保存，正在等待刷图任务开始。');
				requestStatus();
			}
		} else {
			let text = '上传失败，请重试。';
			if (request.response && request.response.message) {
				text = request.response.message;
			}
			if (request.response?.code === 'SLOT_CHANGED') {
				const message = `图片 ${saveSlot} 已被更新，请查看相册后重新确认是否替换。`;
				showTransferError('相册内容已更新', message, 'SLOT_CHANGED');
				loadAlbum({message, error: true});
			} else {
				const titles = {400: '图片数据错误', 408: '图片传输超时', 409: '设备忙', 500: '图片保存失败', 503: '图片存储未就绪'};
				showTransferError(titles[request.status] || '上传失败', text, `HTTP_${request.status}`);
				if (request.status === 409) {
					requestStatus();
				}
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
		requestStatus(true);
	}
});

window.addEventListener('online', () => requestStatus(true));
document.addEventListener('visibilitychange', () => {
	if (document.visibilityState === 'visible') {
		requestStatus(true);
	}
});

updateControls();
requestStatus();
