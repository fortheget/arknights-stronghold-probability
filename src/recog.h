#pragma once
// 识别器接口：返回 0=正常 2=识别不完整 -1=失败
extern "C" int RecogRun(const wchar_t* imagePath, const wchar_t* outPath,
                        int* outIcons, int* outBans, int* outAmbiguous,
                        char* errBuf, int errBufSize);
