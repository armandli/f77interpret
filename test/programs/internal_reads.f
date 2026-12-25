C     READ from internal files: variables, substrings, array elements and
C     arrays, whose elements are the records
      PROGRAM INTERN
      CHARACTER*8 S, L(3)
      CHARACTER*20 F
      CHARACTER*3 W(4)
      CHARACTER*20 T
      LOGICAL P, Q
      CHARACTER*5 V(3)
      INTEGER N(4), G
      REAL X
      COMPLEX Z
      S = '12345678'
      READ (S, '(2I2)') I, J
      READ (S(3:5), '(I4)') K
      PRINT *, I, J, K
C     the variable itself
      READ (S, '(T5, A)') S(1:4)
      PRINT *, S
      L(1) = ' 1 2 3 4'
      L(2) = ' 5 6'
      L(3) = 'end'
      READ (L, '(2I2)') N
      PRINT *, N
      READ (L(2), 10) N(1), N(2)
      PRINT *, N(1), N(2)
      READ (L, '(///, I2)', IOSTAT=I) N(1)
      PRINT *, I, N(1)
      READ (L, '(A3, :, /, A3)') (W(I), I = 1, 3)
      PRINT *, (W(I), I = 1, 3)
      READ (L, '(I2)', IOSTAT=I) N
      PRINT *, I
C     one record gives blank ones after it
      READ (S, '(A3)') W
      PRINT *, W
C     formats at run time
      F = '(I2, F3.1, 2F2.1)'
      READ (S, F) I, X
      PRINT *, I, X
      ASSIGN 10 TO G
      S = '1234'
      READ (S, G) I, J
      PRINT *, I, J
      S = '1.5 -2.5'
      READ (S, '(2F4.0)') Z
      PRINT *, Z
      S = '  x'
      READ (S, '(I3)', ERR=20) I
      PRINT *, 'not here'
   20 S = '123'
      READ (S, '(I3, I3)', END=30) I, J, K
      PRINT *, I, J, K
   30 CONTINUE
C     back into the blanks at the end, where a field was before
      T = 'KEYXX'
      DO 40 K = 1, 2
      READ (T, '(5X, A5, TL5, I5)', IOSTAT=I) V(1), J
      PRINT *, I, J, V(1)
      READ (T, '(A5, A5, TL5, I5)', IOSTAT=I) V(1), V(2), J
      PRINT *, I, J, V(1), V(2)
      READ (T, '(5X, I5, TL5, I5)', IOSTAT=I) J, L1
      PRINT *, I, J, L1
   40 T = 'KEY'
      READ (T, '(A5, A5, TL5, A5)', IOSTAT=I) V
      PRINT *, I, V
C     a field wider than its item gives the last characters, not blanks
C     at the end, unless the format has a slash or the file is an array
      T = 'HELLO'
      READ (T, '(A20)') V(1), V(2)
      PRINT *, V(1), V(2), '['
      T = 'ABCDEFGHIJKL'
      READ (T, '(A20)') V(1)
      READ (T, '(G20.2)') V(2)
      READ (T, '(A20, /)') V(3)
      PRINT *, V
      S = 'KEY'
      READ (S, '(A5)') W(1)
      READ (S, '(A5, /)') W(2)
      READ (S, '(A2, A6)') W(3), W(4)
      PRINT *, W
      L(1) = 'KEY'
      READ (L, '(A5)') W(1)
      READ (L(1), '(3X, A5)') W(2)
      PRINT *, W(1), W(2), '['
      S = ' T'
      READ (S, '(L8, TL8, G8.1)') P, Q
      READ (S, '(4X, L4)', IOSTAT=I) P
      PRINT *, P, Q, I
      S = '1'
      F = '(I1'
      READ (S, F, IOSTAT=I) J
      PRINT *, I
      S = '1'
      READ (S, '(''x'', I1)', IOSTAT=I) J
      PRINT *, I
      S = '1'
      READ (S, '(F1.0)', IOSTAT=I) J
      PRINT *, I
   10 FORMAT (2I2)
      END
