// The standalone rule for an HTML file: nothing may point outside the file, except plain anchor links to
// obsproject.com and Microsoft pages. Returns a list of problems (empty when the file stands alone).
export function standaloneProblems(html) {
	const bad = [];
	for (const m of html.matchAll(/\b(?:src|href|action|poster|srcset)\s*=\s*("([^"]*)"|'([^']*)')/gi)) {
		const v = m[2] ?? m[3];
		if (/^data:image\/(png|jpeg|svg\+xml);base64,/i.test(v)) continue;
		if (/^#/.test(v)) continue;
		if (/^https:\/\/(www\.)?(obsproject\.com|support\.microsoft\.com|learn\.microsoft\.com|aka\.ms|www\.microsoft\.com)\//i.test(v) && /^href/i.test(m[0])) continue;
		bad.push(m[0].slice(0, 80));
	}
	for (const m of html.matchAll(/url\(\s*([^)]*)\)/gi)) if (!/^["']?data:/i.test(m[1].trim())) bad.push("url(" + m[1].slice(0, 60));
	if (/@import/i.test(html)) bad.push("@import");
	if (/<link\b/i.test(html)) bad.push("<link>");
	if (/<script\b[^>]*\bsrc\b/i.test(html)) bad.push("<script src>");
	if (/<img\b(?![^>]*\bsrc="data:)/i.test(html)) bad.push("<img> without a data URI");
	return bad;
}
