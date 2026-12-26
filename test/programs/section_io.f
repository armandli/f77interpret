C     Array sections as items of input and output and as internal files
C     (ADR-061).
      PROGRAM SECIO
      INTEGER A(8), M(3,4), I, J, K
      REAL X(3,2)
      CHARACTER*12 C(4), D(2,3)*6, L*30
      DO 10 J = 1, 4
        DO 10 I = 1, 3
          M(I,J) = 10 * I + J
   10 CONTINUE
      A = 0
      X = 0
      PRINT *, M(2,:), (M(I,3:1:-1), I = 1, 3, 2), M(3:2,1)
      WRITE (*, '(4I4)') M(::2,:), (I, M(I:3,I), I = 1, 3)
      L = '1 2 3 4 5 6 7 8 9'
      READ (L, *) A(8:1:-2), A(1:3:2)
      PRINT *, A
      READ (L, '(3(I1,1X))') M(2,2:4)
      PRINT *, M
      READ (L, *) (M(I,:), I = 3, 2, -1)
      PRINT *, M
      READ (L, *, IOSTAT=K) A(5:7), M(1:2,:)
      PRINT *, K, A, M
      READ (L, *, END=20) M
      PRINT *, 'not here'
   20 PRINT *, M(3,:)
      READ (L(2:), '(I2,L1)', ERR=30) A(1:3:2)
      PRINT *, 'not here'
   30 PRINT *, 'error'
C     unformatted, direct and formatted units
      OPEN (9, STATUS='SCRATCH', FORM='UNFORMATTED')
      WRITE (9) M(2,:), M(:,1)
      REWIND 9
      READ (9) A(1:7:2), A(8:6:-1)
      CLOSE (9)
      PRINT *, A
      OPEN (9, STATUS='SCRATCH', FORM='UNFORMATTED', ACCESS='DIRECT',
     &  RECL=64)
      WRITE (9, REC=2) M(3:1:-1,2:3)
      READ (9, REC=2) M(:,3:4)
      READ (9, REC=2, IOSTAT=K) M(:,1:2)
      CLOSE (9)
      PRINT *, K, M
      OPEN (9, STATUS='SCRATCH')
      WRITE (9, '(3F6.2)') X(1:3:2,:) + 1.5
      REWIND 9
      READ (9, '(3F6.2)') X(3:1:-2,:)
      CLOSE (9)
      PRINT *, X
C     internal files with and without gaps
      C = 'first'
      WRITE (C(2:3), '(I5)') 12, 34
      PRINT '(1X,4A)', C
      WRITE (C(::2), '(A,I3)') 'a', 1, 'b', 2
      PRINT '(1X,4A)', C
      WRITE (C(4:1:-3), '(2I3)') A(1:4)
      PRINT '(1X,4A)', C
      READ (C(4:1:-3), '(2I3)') A(8:5:-1)
      PRINT *, A
      D = '-'
      WRITE (D(2,:), '(I6)', IOSTAT=K) 1, 2, 3
      PRINT '(1X,6A)', D
      PRINT *, K
      READ (D(2,3:1:-1), *) A(1:3)
      PRINT *, A
      READ (D(2,2:3), *, IOSTAT=K) A(1:3)
      PRINT *, K
      WRITE (C(1:0), '(A)', IOSTAT=K) 'x'
      PRINT *, K
C     CHARACTER items
      C = 'abcdefghijkl'
      READ (L, '(2A3)') C(1:3:2)(2:4)
      PRINT *, C(:)(:5)
      PRINT '(1X,3A3)', C(3:1:-1)(1:3)
      END
