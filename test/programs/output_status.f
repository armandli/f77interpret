C     IOSTAT= and ERR=.
      PROGRAM OUTSTA
      CHARACTER*6 C, C2(2), F
      INTEGER*8 J
      INTEGER IOS(3)
      EXTERNAL NEXT
      IOS(2) = 99
      WRITE (*, '(I5)', IOSTAT=IOS(2)) IOS(2)
C     a value that does not fit in the record: -2, no error to ERR=
      C = 'abcdef'
      WRITE (C, '(I2, I5)', IOSTAT=I, ERR=90) 1, 2
      PRINT *, C, I
C     more records than the file has: -1
      WRITE (C2, '(I2)', IOSTAT=I, ERR=90) 1, 2, 3
      PRINT *, I
C     an item of the wrong type
      WRITE (C, '(I2, I5)', IOSTAT=J, ERR=10) 1, 2.5
      PRINT *, 'not here'
 10   PRINT *, J
      WRITE (C, '(F5.1)', ERR=20) 1
      PRINT *, 'not here'
 20   F = '(I2'
      WRITE (C, F // ',Q)', IOSTAT=I) 1
      PRINT *, I
      WRITE (C, '(1X)', IOSTAT=I) 1
      PRINT *, I
      WRITE (C, '(12PE20.3)', IOSTAT=I) 1.0
      PRINT *, I
      WRITE (*, '(I5, F5.1)', IOSTAT=I) 1, 2
      WRITE (*, '(1X, A)') 'the same record'
C     items after an error are evaluated
      WRITE (C, '(F5.1)', IOSTAT=I) NEXT(1), NEXT(2)
      PRINT *, I, NEXT(3)
C     an implied DO ends after an error
      WRITE (C, '(I2, F2.0, I2)', IOSTAT=I) (NEXT(1), J = 1, 9)
      PRINT *, I, J, NEXT(0)
      WRITE (C, '(F2.0)', IOSTAT=I) (1, (NEXT(1), K = 1, 4), J = 3, 5)
      PRINT *, I, J, K, NEXT(0)
      STOP
 90   PRINT *, 'not here'
      END

      INTEGER FUNCTION NEXT(I)
      SAVE N
      DATA N / 0 /
      N = N + I
      NEXT = N
      END
