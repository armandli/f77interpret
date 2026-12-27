C     ARRAYS: bounds, storage order, implied DO, DATA, and arrays as
C     arguments with adjustable and assumed size
      PROGRAM ARRAYS
      INTEGER N, M
      PARAMETER (N = 3, M = 4)
      INTEGER A(N, M), B(-2:2), CUBE(2, 2, 2), FLAT(N * M)
      REAL VECTOR(5)
      LOGICAL MASK(4)
      INTEGER I, J, K, ISUM
      EXTERNAL ISUM
      EQUIVALENCE (A, FLAT)
      DATA B /5*7/, VECTOR /2*1.5, 3*0.0/
      DATA (MASK(I), I = 1, 4) /.TRUE., 2*.FALSE., .TRUE./
      DATA (((CUBE(I, J, K), I = 1, 2), J = 1, 2), K = 1, 2)
     &     /1, 2, 3, 4, 5, 6, 7, 8/
      DO 10 J = 1, M
        DO 10 I = 1, N
10        A(I, J) = 10 * I + J
C     the first subscript changes fastest
      PRINT *, 'STORAGE', FLAT
      DO 20 I = 1, N
20      PRINT *, 'ROW', I, (A(I, J), J = 1, M)
      B(-2) = 0
      B(B(-2)) = -1
      PRINT *, 'BOUNDS ', B
      PRINT *, 'DATA   ', VECTOR, MASK
      PRINT *, 'CUBE   ', CUBE(2, 1, 2), (CUBE(1, 1, K), K = 1, 2)
      PRINT *, 'SUMS   ', ISUM(FLAT, N * M), ISUM(A(1, 2), N)
      CALL TRANSP(A, N, M, FLAT(1))
      CALL SHOW(A, N, M)
      END
C     an assumed-size array takes any array or the rest of one
      INTEGER FUNCTION ISUM(V, N)
      INTEGER N, V(*), I
      ISUM = 0
      DO 10 I = 1, N
10      ISUM = ISUM + V(I)
      END
C     adjustable bounds; elements are changed for the caller
      SUBROUTINE TRANSP(A, N, M, FIRST)
      INTEGER N, M, A(N, M), FIRST, I, J, T
      DO 10 I = 1, N
        DO 10 J = I + 1, MIN(N, M)
          T = A(I, J)
          A(I, J) = A(J, I)
10        A(J, I) = T
      END
      SUBROUTINE SHOW(A, N, M)
      INTEGER N, M, A(0:N - 1, 0:M - 1), I, J
      DO 10 I = 0, N - 1
10      PRINT 20, (A(I, J), J = 0, M - 1)
20    FORMAT (1X, 'SWAPPED', 10I4)
      END
