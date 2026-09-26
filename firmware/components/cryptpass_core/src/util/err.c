/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/cp.h"

const char *cp_err_str(int err)
{
    switch (err) {
    case CP_OK: return "OK";
    case CP_ERR_NOMEM: return "Out of memory";
    case CP_ERR_IO: return "Storage I/O error";
    case CP_ERR_FORMAT: return "Invalid or unsupported file";
    case CP_ERR_AUTH: return "Wrong password";
    case CP_ERR_UNSUPPORTED: return "Unsupported format feature";
    case CP_ERR_LIMIT: return "Size limit exceeded";
    case CP_ERR_CRYPTO: return "Crypto failure";
    case CP_ERR_STATE: return "Not allowed now";
    case CP_ERR_NOT_FOUND: return "Not found";
    case CP_ERR_INTEGRITY: return "Data corrupted";
    case CP_ERR_LOCKED_OUT: return "Too many attempts - wait";
    case CP_ERR_NOT_PROVISIONED: return "Device key not provisioned";
    case CP_ERR_ARG: return "Invalid argument";
    case CP_ERR_DENIED: return "Denied";
    case CP_ERR_BUSY: return "Busy";
    case CP_ERR_KDF_TOO_LARGE: return "KDF memory too large for device";
    case CP_ERR_ABORTED: return "Aborted";
    case CP_ERR_WEAK: return "Password too weak";
    case CP_ERR_KDBX3: return "KDBX 3.x file: save it as KDBX 4 in KeePassXC first";
    default: return "Error";
    }
}
