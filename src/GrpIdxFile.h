#ifndef KYS_SRC_GRP_IDX_FILE_H
#define KYS_SRC_GRP_IDX_FILE_H

#include <string>

class GrpIdxFile
{
public:
    static int readFile(const std::string& filename, void* s, int length);
    static int writeFile(const std::string& filename, void* s, int length);
};

#endif // KYS_SRC_GRP_IDX_FILE_H
