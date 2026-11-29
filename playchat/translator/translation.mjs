import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { createHash } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { cleanSource, cleanTranslation } from './protocol.mjs';

const root=path.dirname(fileURLToPath(import.meta.url));
export async function createTranslator() {
  vm.runInThisContext(fs.readFileSync(path.join(root,'engine','bergamot-translator.js'),'utf8'));
  const wasm=fs.readFileSync(path.join(root,'engine','bergamot-translator.wasm'));
  if (createHash('sha256').update(wasm).digest('hex') !== 'f38ef807636a7c994afedaab7ff8ffe0d590d21897f05139f747b80fd7bbe926')
    throw new Error('翻译引擎校验失败，请重新解压完整包');
  let bergamot;
  await new Promise((resolve,reject) => {
    bergamot=globalThis.loadBergamot({
      INITIAL_MEMORY:96*1024*1024, wasmBinary:wasm,
      print:()=>{},printErr:s=>process.stderr.write(String(s)+'\n'),
      onRuntimeInitialized:()=>queueMicrotask(resolve),onAbort:e=>reject(new Error(String(e))),
    });
  });
  function aligned(name, size, alignment, expected) {
    const error = '模型文件校验失败，请重新解压完整包：' + name;
    const fd = fs.openSync(path.join(root, 'model', name), 'r');
    let memory;
    try {
      if (fs.fstatSync(fd).size !== size) throw new Error(error);
      memory = new bergamot.AlignedMemory(size, alignment);
      const bytes = memory.getByteArrayView();
      let offset = 0;
      while (offset < size) {
        const read = fs.readSync(fd, bytes, offset, size - offset, offset);
        if (read === 0) throw new Error(error);
        offset += read;
      }
      if (fs.fstatSync(fd).size !== size || createHash('sha256').update(bytes).digest('hex') !== expected)
        throw new Error(error);
      return memory;
    } catch (failure) {
      memory?.delete();
      throw failure;
    } finally {
      fs.closeSync(fd);
    }
  }
  const weights = aligned('model.zhen.intgemm.alphas.bin', 43_977_788, 256,
    '38c918fa9f7f5e1f5b36471c12cab112060b7ea68415aa351570740beb60736c');
  let vocab;
  try {
    vocab = aligned('vocab.zhen.spm', 1_359_697, 64,
      'dff594318ab7d8b7b60b844ab98ebe6b932ae8045fab15235404c787715965b3');
  } catch (failure) {
    weights.delete();
    throw failure;
  }
  const lex=new bergamot.AlignedMemory(0,64);
  const vocabs=new bergamot.AlignedMemoryList();vocabs.push_back(vocab);
  const config=Object.entries({'beam-size':1,normalize:1.0,'word-penalty':0,'max-length-break':128,
    'mini-batch-words':256,workspace:32,'max-length-factor':2.0,'skip-cost':true,'cpu-threads':0,
    quiet:true,'quiet-translation':true,'gemm-precision':'int8shiftAlphaAll',alignment:'soft'})
    .map(([k,v])=>`${k}: ${v}`).join('\n')+'\n';
  const model=new bergamot.TranslationModel('zh','en',config,weights,lex,vocabs,null);
  const service=new bergamot.BlockingService({cacheSize:0});
  return function translate(text) {
    const source=cleanSource(text);
    const texts=new bergamot.VectorString();texts.push_back(source);
    const options=new bergamot.VectorResponseOptions();
    options.push_back({qualityScores:false,alignment:false,html:false,sentenceMappings:false});
    let responses, response;
    try {
      responses=service.translate(model,texts,options);response=responses.get(0);
      return cleanTranslation(response.getTranslatedText());
    } finally {
      response?.delete();responses?.delete();options.delete();texts.delete();
    }
  };
}
