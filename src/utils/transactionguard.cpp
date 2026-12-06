#include "transactionguard.h"


thread_local QHash<QString, int> TransactionGuard::s_nestingByConnection;
