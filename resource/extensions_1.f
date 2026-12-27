C     EXTENSIONS: whole arrays, sections, constructors, constant arrays
C     and vector subscripts as in Fortran 90
      PROGRAM EXTENS
      INTEGER A(3, 4), V(6), ORDER(6), PRIMES(6), I
      REAL X(6), Y(6)
      CHARACTER*4 WORDS(3)
      PARAMETER (PRIMES = [2, 3, 5, 7, 11, 13])
      DATA ORDER /6, 4, 2, 5, 3, 1/, WORDS /'ABCD', 'EFGH', 'IJKL'/
C     constructors with implied DO, RESHAPE
      A = RESHAPE([(I, I = 1, 12)], [3, 4])
      V = (/ (I * I, I = 1, 6) /)
      PRINT *, 'ROW      ', A(2, :)
      PRINT *, 'BACKWARD ', V(6:1:-1)
      PRINT *, 'EVERY 2ND', V(::2)
C     expressions and functions of whole arrays
      X = V / 2.0 + 1
      Y = SQRT(X) * [1.0, -1.0, 1.0, -1.0, 1.0, -1.0]
      PRINT 10, X, Y
10    FORMAT (1X, 'X', 6F8.3 / 1X, 'Y', 6F8.3)
      PRINT *, 'REDUCED  ', SUM(A), MAXVAL(V), SUM(A, DIM = 1)
      PRINT *, 'MASKED   ', SUM(V, MASK = MOD(V, 2) .EQ. 1),
     &         COUNT(Y .GT. 0), ANY(V .EQ. 25)
      PRINT *, 'PRODUCT  ', MATMUL(A(:, 1:2), TRANSPOSE(A(:2, 1:2)))
C     PARAMETER arrays in constant expressions
      PRINT *, 'PRIMES   ', PRIMES(3), SUM(PRIMES), PRIMES(4:)
C     vector subscripts gather and scatter
      PRINT *, 'GATHERED ', V(ORDER)
      V(ORDER) = V
      PRINT *, 'SCATTERED', V
      V([1, 3]) = 0
      PRINT *, 'ZEROED   ', V, V(PACK(ORDER, V .NE. 0))
C     sections as targets, substrings of sections
      A(:, 2:3) = 0
      A(2, ::3) = A(2, ::3) * 100
      PRINT 20, (A(I, :), I = 1, 3)
20    FORMAT (1X, 4I6)
      WORDS(:)(2:3) = '--'
      PRINT *, WORDS, WORDS([3, 1])(1:1)
      END
