C     Standard input: no READ waits for a line it does not need
      CHARACTER*2 C
      READ *, I, J
      READ (5, *) C
      READ (*, *) K
      PRINT *, I, J, C, K
      END
