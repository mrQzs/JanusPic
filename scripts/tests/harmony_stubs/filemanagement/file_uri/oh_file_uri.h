#pragma once

enum FileManagement_ErrCode {
    ERR_OK = 0,
    ERR_PARAMS = 401,
};

inline FileManagement_ErrCode OH_FileUri_GetPathFromUri(const char* uri, unsigned int, char** result) {
    (void)uri;
    if (result) *result = nullptr;
    return ERR_PARAMS;
}
