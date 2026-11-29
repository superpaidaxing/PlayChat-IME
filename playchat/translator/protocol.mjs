const decoder = new TextDecoder('utf-8', {fatal: true});
export function encode(text) { return Buffer.from(text, 'utf8').toString('hex'); }
export function decode(hex) {
  if (!/^(?:[0-9a-f]{2})*$/i.test(hex) || hex.length > 16384) throw new Error('消息编码无效或过长');
  return decoder.decode(Buffer.from(hex, 'hex'));
}
export function cleanSource(text) {
  if (typeof text !== 'string' || [...text].length > 512 || /[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/u.test(text))
    throw new Error('请使用不超过512字的正常文本');
  const result = text.replace(/\s+/gu, ' ').trim();
  if (!result) throw new Error('请先输入中文');
  return result;
}
export function cleanTranslation(text) {
  if (typeof text !== 'string' || /[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/u.test(text))
    throw new Error('译文包含控制字符，请重试');
  const result = text.replace(/\s+/gu, ' ').trim();
  if (!result || result.length > 2048) throw new Error('译文为空或过长，请缩短原文重试');
  if (/\p{Script=Han}/u.test(result)) throw new Error('译文仍含中文，已阻止回填，请改写原文再试');
  return result;
}
export function parseRequest(line) {
  if (line.length > 16384) throw new Error('消息过长');
  const fields=line.split('\t');
  if (fields.length !== 3 || fields[0] !== 'TRANSLATE' || !/^[1-9][0-9]{0,8}$/.test(fields[1]))
    throw new Error('请求格式无效');
  return {id: Number(fields[1]), source: cleanSource(decode(fields[2]))};
}
