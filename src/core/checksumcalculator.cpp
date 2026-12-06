/*
 * DataClonePro - Checksum Calculator Implementation
 * Copyright (C) 2026
 *
 * Strategy pattern implementation for all supported checksum algorithms.
 * Uses the same library APIs as the existing FileCopier inline code:
 *   - MD5/SHA256: OpenSSL EVP (EVP_MD_CTX)
 *   - XXH64:     xxhash.h (XXH64_state_t)
 *   - XXH3:       xxhash.h (XXH3_state_t, 64-bit)
 *   - XXH128:     xxhash.h (XXH3_state_t, 128-bit)
 *   - BLAKE3:     blake3.h (blake3_hasher)
 *   - FileSize:   simple byte accumulator
 */

#include "checksumcalculator.h"

#include <QByteArray>
#include <QDebug>
#include <openssl/evp.h>

#if defined(LIBRESSL_VERSION_NUMBER) || OPENSSL_VERSION_NUMBER < 0x10100000L
#define EVP_MD_CTX_new()   EVP_MD_CTX_create()
#define EVP_MD_CTX_free(c) EVP_MD_CTX_destroy(c)
#endif
#include "xxhash.h"
#include "blake3.h"






namespace {

struct Md5State {
    EVP_MD_CTX* ctx = nullptr;
};

struct Sha256State {
    EVP_MD_CTX* ctx = nullptr;
};

struct Xxh64State {
    XXH64_state_t* state = nullptr;
};

struct Xxh3State {
    XXH3_state_t* state = nullptr;
};


struct Xxh128State {
    XXH3_state_t* state = nullptr;
};

struct Blake3State {
    blake3_hasher hasher;
};

} 





ChecksumCalculator::ChecksumCalculator(ChecksumAlgorithm type)
    : m_type(type)
{
}

ChecksumCalculator::~ChecksumCalculator()
{
    freeState();
}





ChecksumCalculator::ChecksumCalculator(ChecksumCalculator&& other) noexcept
    : m_type(other.m_type)
    , m_state(other.m_state)
    , m_fileSizeAccumulator(other.m_fileSizeAccumulator)
    , m_error(other.m_error)
{
    other.m_state = nullptr;
    other.m_fileSizeAccumulator = 0;
    other.m_error = false;
}

ChecksumCalculator& ChecksumCalculator::operator=(ChecksumCalculator&& other) noexcept
{
    if (this != &other) {
        freeState();
        m_type = other.m_type;
        m_state = other.m_state;
        m_fileSizeAccumulator = other.m_fileSizeAccumulator;
        m_error = other.m_error;
        other.m_state = nullptr;
        other.m_fileSizeAccumulator = 0;
        other.m_error = false;
    }
    return *this;
}





void ChecksumCalculator::init()
{
    
    freeState();

    m_fileSizeAccumulator = 0;
    m_error = false;

    switch (m_type) {
    case ChecksumAlgorithm::MD5: {
        auto* s = new Md5State;
        s->ctx = EVP_MD_CTX_new();
        if (s->ctx) {
            if (!EVP_DigestInit_ex(s->ctx, EVP_md5(), nullptr)) {
                EVP_MD_CTX_free(s->ctx);
                s->ctx = nullptr;
            }
        }
        
        
        if (!s->ctx) {
            delete s;
            m_state = nullptr;
            qWarning() << "ChecksumCalculator: Failed to initialize MD5 context";
        } else {
            m_state = s;
        }
        break;
    }
    case ChecksumAlgorithm::SHA256: {
        auto* s = new Sha256State;
        s->ctx = EVP_MD_CTX_new();
        if (s->ctx) {
            if (!EVP_DigestInit_ex(s->ctx, EVP_sha256(), nullptr)) {
                EVP_MD_CTX_free(s->ctx);
                s->ctx = nullptr;
            }
        }
        if (!s->ctx) {
            delete s;
            m_state = nullptr;
            qWarning() << "ChecksumCalculator: Failed to initialize SHA256 context";
        } else {
            m_state = s;
        }
        break;
    }
    case ChecksumAlgorithm::XXH64: {
        auto* s = new Xxh64State;
        s->state = XXH64_createState();
        if (s->state) {
            
            if (XXH64_reset(s->state, 0) != XXH_OK) {
                XXH64_freeState(s->state);
                s->state = nullptr;
            }
        }
        if (!s->state) {
            delete s;
            m_state = nullptr;
            qWarning() << "ChecksumCalculator: Failed to initialize XXH64 state";
        } else {
            m_state = s;
        }
        break;
    }
    case ChecksumAlgorithm::XXH3: {
        auto* s = new Xxh3State;
        s->state = XXH3_createState();
        if (s->state) {
            if (XXH3_64bits_reset(s->state) != XXH_OK) {
                XXH3_freeState(s->state);
                s->state = nullptr;
            }
        }
        if (!s->state) {
            delete s;
            m_state = nullptr;
            qWarning() << "ChecksumCalculator: Failed to initialize XXH3 state";
        } else {
            m_state = s;
        }
        break;
    }
    case ChecksumAlgorithm::XXH128: {
        auto* s = new Xxh128State;
        s->state = XXH3_createState();
        if (s->state) {
            if (XXH3_128bits_reset(s->state) != XXH_OK) {
                XXH3_freeState(s->state);
                s->state = nullptr;
            }
        }
        if (!s->state) {
            delete s;
            m_state = nullptr;
            qWarning() << "ChecksumCalculator: Failed to initialize XXH128 state";
        } else {
            m_state = s;
        }
        break;
    }
    case ChecksumAlgorithm::BLAKE3: {
        auto* s = new (std::nothrow) Blake3State;
        if (!s) {
            m_state = nullptr;
            qWarning() << "ChecksumCalculator: Failed to allocate BLAKE3 state";
        } else {
            blake3_hasher_init(&s->hasher);
            m_state = s;
        }
        break;
    }
    case ChecksumAlgorithm::FileSize:
        
        m_state = nullptr;
        break;
    }
}





void ChecksumCalculator::update(const char* data, qint64 size)
{
    if (size <= 0 || !data) return;

    if (m_type != ChecksumAlgorithm::FileSize && !m_state) {
        qWarning() << "ChecksumCalculator::update() called on invalid state";
        return;
    }

    switch (m_type) {
    case ChecksumAlgorithm::MD5: {
        auto* s = static_cast<Md5State*>(m_state);
        if (s && s->ctx) {
            if (EVP_DigestUpdate(s->ctx, data, static_cast<size_t>(size)) != 1) {
                m_error = true;
            }
        }
        break;
    }
    case ChecksumAlgorithm::SHA256: {
        auto* s = static_cast<Sha256State*>(m_state);
        if (s && s->ctx) {
            if (EVP_DigestUpdate(s->ctx, data, static_cast<size_t>(size)) != 1) {
                m_error = true;
            }
        }
        break;
    }
    case ChecksumAlgorithm::XXH64: {
        auto* s = static_cast<Xxh64State*>(m_state);
        if (s && s->state) {
            if (XXH64_update(s->state, data, static_cast<size_t>(size)) != XXH_OK) {
                m_error = true;
            }
        }
        break;
    }
    case ChecksumAlgorithm::XXH3: {
        auto* s = static_cast<Xxh3State*>(m_state);
        if (s && s->state) {
            if (XXH3_64bits_update(s->state, data, static_cast<size_t>(size)) != XXH_OK) {
                m_error = true;
            }
        }
        break;
    }
    case ChecksumAlgorithm::XXH128: {
        auto* s = static_cast<Xxh128State*>(m_state);
        if (s && s->state) {
            if (XXH3_128bits_update(s->state, data, static_cast<size_t>(size)) != XXH_OK) {
                m_error = true;
            }
        }
        break;
    }
    case ChecksumAlgorithm::BLAKE3: {
        auto* s = static_cast<Blake3State*>(m_state);
        if (s) {
            blake3_hasher_update(&s->hasher, data, static_cast<size_t>(size));
        }
        break;
    }
    case ChecksumAlgorithm::FileSize:
        m_fileSizeAccumulator += size;
        break;
    }
}





QString ChecksumCalculator::finalize()
{
    if (m_error) {
        freeState();
        qWarning() << "ChecksumCalculator::finalize() called after update error";
        return QString();
    }

    QString result;

    switch (m_type) {
    case ChecksumAlgorithm::MD5: {
        auto* s = static_cast<Md5State*>(m_state);
        if (s && s->ctx) {
            unsigned char digest[EVP_MAX_MD_SIZE];
            unsigned int digestLen = 0;
            if (EVP_DigestFinal_ex(s->ctx, digest, &digestLen) != 1) {
                qWarning() << "ChecksumCalculator: EVP_DigestFinal_ex failed for MD5";
                m_error = true;
                break;
            }
            result = QByteArray(reinterpret_cast<const char*>(digest), digestLen).toHex();
        }
        break;
    }
    case ChecksumAlgorithm::SHA256: {
        auto* s = static_cast<Sha256State*>(m_state);
        if (s && s->ctx) {
            unsigned char digest[EVP_MAX_MD_SIZE];
            unsigned int digestLen = 0;
            if (EVP_DigestFinal_ex(s->ctx, digest, &digestLen) != 1) {
                qWarning() << "ChecksumCalculator: EVP_DigestFinal_ex failed for SHA256";
                m_error = true;
                break;
            }
            result = QByteArray(reinterpret_cast<const char*>(digest), digestLen).toHex();
        }
        break;
    }
    case ChecksumAlgorithm::XXH64: {
        auto* s = static_cast<Xxh64State*>(m_state);
        if (s && s->state) {
            XXH64_hash_t hash = XXH64_digest(s->state);
            result = QString("%1").arg(hash, 16, 16, QChar('0'));
        }
        break;
    }
    case ChecksumAlgorithm::XXH3: {
        auto* s = static_cast<Xxh3State*>(m_state);
        if (s && s->state) {
            XXH64_hash_t hash = XXH3_64bits_digest(s->state);
            result = QString("%1").arg(hash, 16, 16, QChar('0'));
        }
        break;
    }
    case ChecksumAlgorithm::XXH128: {
        auto* s = static_cast<Xxh128State*>(m_state);
        if (s && s->state) {
            XXH128_hash_t hash = XXH3_128bits_digest(s->state);
            result = QString("%1%2")
                .arg(hash.high64, 16, 16, QChar('0'))
                .arg(hash.low64, 16, 16, QChar('0'));
        }
        break;
    }
    case ChecksumAlgorithm::BLAKE3: {
        auto* s = static_cast<Blake3State*>(m_state);
        if (s) {
            uint8_t output[BLAKE3_OUT_LEN];
            blake3_hasher_finalize(&s->hasher, output, BLAKE3_OUT_LEN);
            result = QByteArray(reinterpret_cast<const char*>(output), BLAKE3_OUT_LEN).toHex();
        }
        break;
    }
    case ChecksumAlgorithm::FileSize:
        result = QString::number(m_fileSizeAccumulator);
        
        
        
        m_fileSizeAccumulator = 0;
        break;
    }

    
    freeState();
    m_error = false;
    return result;
}





void ChecksumCalculator::reset()
{
    freeState();
    init();
}





ChecksumAlgorithm ChecksumCalculator::type() const
{
    return m_type;
}

bool ChecksumCalculator::isValid() const
{
    if (m_type == ChecksumAlgorithm::FileSize) {
        return !m_error;
    }
    return m_state != nullptr && !m_error;
}





void ChecksumCalculator::freeState()
{
    if (!m_state) return;

    switch (m_type) {
    case ChecksumAlgorithm::MD5: {
        auto* s = static_cast<Md5State*>(m_state);
        if (s->ctx) EVP_MD_CTX_free(s->ctx);
        delete s;
        break;
    }
    case ChecksumAlgorithm::SHA256: {
        auto* s = static_cast<Sha256State*>(m_state);
        if (s->ctx) EVP_MD_CTX_free(s->ctx);
        delete s;
        break;
    }
    case ChecksumAlgorithm::XXH64: {
        auto* s = static_cast<Xxh64State*>(m_state);
        if (s->state) XXH64_freeState(s->state);
        delete s;
        break;
    }
    case ChecksumAlgorithm::XXH3: {
        auto* s = static_cast<Xxh3State*>(m_state);
        if (s->state) XXH3_freeState(s->state);
        delete s;
        break;
    }
    case ChecksumAlgorithm::XXH128: {
        auto* s = static_cast<Xxh128State*>(m_state);
        if (s->state) XXH3_freeState(s->state);
        delete s;
        break;
    }
    case ChecksumAlgorithm::BLAKE3: {
        auto* s = static_cast<Blake3State*>(m_state);
        delete s;
        break;
    }
    case ChecksumAlgorithm::FileSize:
        
        break;
    }

    m_state = nullptr;
    m_fileSizeAccumulator = 0;
}
