/*
 * DataClonePro - Checksum Calculator
 * Strategy pattern encapsulating all checksum algorithms with RAII lifecycle management
 * Copyright (C) 2026
 */

#ifndef CHECKSUMCALCULATOR_H
#define CHECKSUMCALCULATOR_H

#include <QString>
#include "models/datamodels.h"

  
class ChecksumCalculator {
public:
    explicit ChecksumCalculator(ChecksumAlgorithm type);
    ~ChecksumCalculator();  

    
    ChecksumCalculator(const ChecksumCalculator&) = delete;
    ChecksumCalculator& operator=(const ChecksumCalculator&) = delete;

    
    ChecksumCalculator(ChecksumCalculator&& other) noexcept;
    ChecksumCalculator& operator=(ChecksumCalculator&& other) noexcept;

      
    void init();

      
    void update(const char* data, qint64 size);

      
    QString finalize();

      
    void reset();

     
    ChecksumAlgorithm type() const;

     
    bool isValid() const;

private:
    void freeState();  

    ChecksumAlgorithm m_type;
    void* m_state = nullptr;

    
    qint64 m_fileSizeAccumulator = 0;

    
    bool m_error = false;
};

#endif 
