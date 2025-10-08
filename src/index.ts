import path from "path";
import { createRequire } from "module";

// ESM не поддерживает require напрямую
const require = createRequire(import.meta.url);

// Импортируем нативный модуль
const bindings = require("bindings");
const native = bindings("md-html-worker");

/**
 * Асинхронно сжимает файл.
 * @param filePath Путь к файлу (относительный или абсолютный)
 * @returns Строка с хэшем результата
 */
export async function compress(filePath: string): Promise<string> {
  const abs = path.resolve(process.cwd(), filePath);
  // В C-коде экспортируется compressFile, а не compress
  return await native.compressFile(abs);
}
