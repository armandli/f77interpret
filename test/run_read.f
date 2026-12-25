C     Standard input, which REWIND moves if it is a file
      M = 0
      READ (*, '(I1)') I
      READ (5, '(I1)') J
      REWIND (5, IOSTAT=K)
      READ (5, '(I1)') L
      IF (K .NE. 0) READ (5, '(I1)', IOSTAT=M) N
      PRINT *, I, J, K, L, M
      END
